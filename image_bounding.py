import posix_ipc
import mmap
import os
import struct
import json
from ultralytics import YOLO
import cv2
import numpy as np
import signal
import atexit
import time

class SharedMemoryManager:
    def __init__(self, name_balloon="BalloonTrackingData", name_image="ProcessedImageData", size_balloon=4096, size_image=2*1024*1024):  # Increased size
        self.name_balloon = name_balloon
        self.name_image = name_image
        self.size_balloon = size_balloon
        self.size_image = size_image
        
        # Semaphore names
        self.sem_balloon_name = f"{name_balloon}_sem"
        self.sem_image_name = f"{name_image}_sem"
        
        self.shm_balloon = None
        self.mm_balloon = None
        self.shm_image = None
        self.mm_image = None
        self.sem_balloon = None
        self.sem_image = None
        
        # Register cleanup handlers
        atexit.register(self.cleanup)
        signal.signal(signal.SIGTERM, self.signal_handler)
        signal.signal(signal.SIGINT, self.signal_handler)

    def signal_handler(self, signum, frame):
        self.cleanup()
        os._exit(1)

    def __enter__(self):
        try:
            # Clean up old resources if they exist
            self._cleanup_existing_resources()
            
            # Create semaphores first
            self.sem_balloon = posix_ipc.Semaphore(
                self.sem_balloon_name,
                flags=posix_ipc.O_CREX,
                initial_value=1
            )
            self.sem_image = posix_ipc.Semaphore(
                self.sem_image_name,
                flags=posix_ipc.O_CREX,
                initial_value=1
            )
            
            # Then create shared memory segments
            self.shm_balloon = posix_ipc.SharedMemory(
                self.name_balloon,
                flags=posix_ipc.O_CREX,
                size=self.size_balloon
            )
            self.mm_balloon = mmap.mmap(
                self.shm_balloon.fd,
                self.shm_balloon.size
            )
            os.close(self.shm_balloon.fd)
            
            self.shm_image = posix_ipc.SharedMemory(
                self.name_image,
                flags=posix_ipc.O_CREX,
                size=self.size_image
            )
            self.mm_image = mmap.mmap(
                self.shm_image.fd,
                self.shm_image.size
            )
            os.close(self.shm_image.fd)
            
            return self
            
        except Exception as e:
            self.cleanup()
            raise RuntimeError(f"Failed to initialize shared memory: {str(e)}")

    def _cleanup_existing_resources(self):
        """Clean up any existing resources that might be left over"""
        # Clean up shared memory
        for name in [self.name_balloon, self.name_image]:
            try:
                shm = posix_ipc.SharedMemory(name)
                shm.unlink()
            except posix_ipc.ExistentialError:
                pass
        
        # Clean up semaphores
        for name in [self.sem_balloon_name, self.sem_image_name]:
            try:
                sem = posix_ipc.Semaphore(name)
                sem.unlink()
            except posix_ipc.ExistentialError:
                pass

    def cleanup(self):
        """Clean up all shared memory and semaphore resources safely"""
        resources = [
            # (resource, close_method, unlink_method)
            (getattr(self, 'mm_balloon', None), 'close', None),
            (getattr(self, 'mm_image', None), 'close', None),
            (getattr(self, 'shm_balloon', None), 'close_fd', 'unlink'),
            (getattr(self, 'shm_image', None), 'close_fd', 'unlink'),
            (getattr(self, 'sem_balloon', None), 'close', 'unlink'),
            (getattr(self, 'sem_image', None), 'close', 'unlink')
        ]

        for resource, close_method, unlink_method in resources:
            if not resource:
                continue
                
            try:
                # First try to close the resource
                if close_method:
                    getattr(resource, close_method)()
            except Exception as e:
                print(f"Warning: Failed to close {type(resource).__name__}: {str(e)}")
                
            try:
                # Then try to unlink if applicable
                if unlink_method:
                    getattr(resource, unlink_method)()
            except Exception as e:
                print(f"Warning: Failed to unlink {type(resource).__name__}: {str(e)}")
        
        # Clear references
        self.mm_balloon = None
        self.shm_balloon = None
        self.mm_image = None
        self.shm_image = None
        self.sem_balloon = None
        self.sem_image = None

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.cleanup()
    
    def write_balloon_data(self, track_history):
        """Write balloon tracking data to shared memory"""
        if not self.mm_balloon:
            raise RuntimeError("Shared memory for balloon tracking not initialized")
            
        data = {
            'balloons': [
                {
                    'id': tid,
                    'color': info['color'],
                    'x1': info['points'][-1][0] if info['points'] else 0,
                    'y1': info['points'][-1][1] if info['points'] else 0,
                    'x2': info['points'][-1][2] if info['points'] else 0,
                    'y2': info['points'][-1][3] if info['points'] else 0
                }
                for tid, info in track_history.items()
            ]
        }
        json_str = json.dumps(data).encode('utf-8')
        
        # Ensure data fits (4 bytes for length + JSON)
        if len(json_str) + 4 > self.size_balloon:
            raise ValueError("Balloon data too large for shared memory")
        
        # Write to shared memory
        self.mm_balloon.seek(0)
        self.mm_balloon.write(struct.pack('I', len(json_str)))  # Write length first
        self.mm_balloon.write(json_str)                         # Then JSON data
        self.mm_balloon.flush()                                # Make sure it's written

    def write_image_data(self, processed_image):
        """Thread-safe write of processed image to shared memory with proper error handling"""
        if not self.mm_image or not self.sem_image:
            raise RuntimeError("Shared memory or semaphore not initialized")

        try:
            # Validate input image
            if processed_image is None or processed_image.size == 0:
                raise ValueError("Invalid image data - None or empty")
            
            # Acquire semaphore lock
            self.sem_image.acquire()
            
            # Compress image to JPEG format
            success, img_encoded = cv2.imencode('.jpg', processed_image, 
                                            [int(cv2.IMWRITE_JPEG_QUALITY), 90])
            if not success:
                raise ValueError("Failed to encode image as JPEG")
                
            img_bytes = img_encoded.tobytes()
            data_length = len(img_bytes)

            # Verify size constraints
            if data_length + 4 > self.size_image:
                raise ValueError(
                    f"Image too large for shared memory: "
                    f"{data_length + 4} > {self.size_image}"
                )

            # Atomic write operation
            self.mm_image.seek(0)
            self.mm_image.write(struct.pack('I', data_length))  # 4-byte length header
            self.mm_image.write(img_bytes)                      # JPEG data
            self.mm_image.flush()                               # Ensure write completes

        except Exception as e:
            print(f"Error writing image to shared memory: {str(e)}")
            raise
            
        finally:
            # Always release semaphore, even if errors occur
            try:
                self.sem_image.release()
            except Exception as sem_err:
                print(f"Warning: Failed to release semaphore: {str(sem_err)}")


def improve_balloon_tracking(model_path, video_source=0):
    """Enhanced balloon detection and tracking with color-based filtering"""
    # Load the YOLO model
    model = YOLO(model_path)
    
    # Open video capture
    cap = cv2.VideoCapture(video_source)
    
    # Tracking parameters
    track_history = {}
    
    # Define color ranges for red and blue balloons (in HSV color space)
    lower_red1 = np.array([0, 120, 70])
    upper_red1 = np.array([10, 255, 255])
    lower_red2 = np.array([170, 120, 70])
    upper_red2 = np.array([180, 255, 255])
    lower_blue = np.array([100, 120, 70])
    upper_blue = np.array([130, 255, 255])
    
    with SharedMemoryManager() as shm_manager:
        while cap.isOpened():
            success, frame = cap.read()
            if not success:
                break
            
            # Convert to HSV for better color detection
            hsv_frame = cv2.cvtColor(frame, cv2.COLOR_BGR2HSV)
            
            # Advanced tracking with multiple parameters
            results = model.track(
                frame, 
                persist=True,
                show_labels=True,
                show_conf=True,
                tracker="bytetrack.yaml",
                conf=0.5,
                iou=0.5
            )
            
            # Process tracking results
            if results[0].boxes is not None:
                boxes = results[0].boxes.xyxy.cpu()
                track_ids = results[0].boxes.id
                
                if track_ids is not None:
                    for box, track_id in zip(boxes, track_ids):
                        # Convert to integers
                        x1, y1, x2, y2 = map(int, box)
                        track_id = int(track_id)
                        
                        # Extract the region of interest
                        balloon_roi = frame[y1:y2, x1:x2]
                        hsv_roi = hsv_frame[y1:y2, x1:x2]
                        
                        # Create masks for red and blue
                        red_mask1 = cv2.inRange(hsv_roi, lower_red1, upper_red1)
                        red_mask2 = cv2.inRange(hsv_roi, lower_red2, upper_red2)
                        red_mask = cv2.bitwise_or(red_mask1, red_mask2)
                        blue_mask = cv2.inRange(hsv_roi, lower_blue, upper_blue)
                        
                        # Calculate color percentages
                        total_pixels = np.prod(balloon_roi.shape[:2])
                        if total_pixels > 0:
                            red_percentage = cv2.countNonZero(red_mask) / total_pixels
                            blue_percentage = cv2.countNonZero(blue_mask) / total_pixels
                            
                            # Determine dominant color
                            if red_percentage > 0.3:
                                color_label = "Red"
                                color = (0, 0, 255)
                            elif blue_percentage > 0.3:
                                color_label = "Blue"
                                color = (255, 0, 0)
                            else:
                                color_label = "Unknown"
                                color = (0, 255, 0)
                        else:
                            color_label = "Unknown"
                            color = (0, 255, 0)
                        
                        # Update tracking history - now storing full bounding box coordinates
                        if track_id not in track_history:
                            track_history[track_id] = {'color': color_label, 'points': []}
                        
                        # Store full bounding box coordinates instead of center point
                        track_history[track_id]['points'].append((x1, y1, x2, y2))
                        track_history[track_id]['points'] = track_history[track_id]['points'][-30:]
                        
                        # Draw tracking path (still using center points for visualization)
                        if len(track_history[track_id]['points']) > 1:
                            # Convert boxes to centers for visualization
                            centers = [((p[0]+p[2])//2, (p[1]+p[3])//2) for p in track_history[track_id]['points']]
                            cv2.polylines(
                                frame, 
                                [np.array(centers)], 
                                isClosed=False, 
                                color=color, 
                                thickness=2
                            )
                        
                        # Display label
                        cv2.putText(frame, f"{color_label} Balloon", (x1, y1 - 10), 
                                    cv2.FONT_HERSHEY_SIMPLEX, 0.5, color, 2)
            
            # Write data to shared memory
            if track_history:
                shm_manager.write_balloon_data(track_history)
            
            # Write processed image to shared memory
            shm_manager.write_image_data(frame)

            # Display results
            annotated_frame = results[0].plot()
            combined_frame = cv2.addWeighted(frame, 0.7, annotated_frame, 0.3, 0)
            cv2.imshow("Enhanced Balloon Tracking", combined_frame)
            
            if cv2.waitKey(1) & 0xFF == ord('q'):
                break
    
    cap.release()
    cv2.destroyAllWindows()



def main():
    model_path = '/home/qb/YoloFolder/balloons2/runs/detect/balloon_11v2_tracker4/weights/best.pt'    
    video_source = 0  # Webcam
    improve_balloon_tracking(model_path, video_source)

if __name__ == "__main__":
    main()
