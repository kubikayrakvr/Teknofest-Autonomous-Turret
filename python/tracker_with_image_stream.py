import argparse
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
import errno 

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
            self._cleanup_existing()
            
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

    def _cleanup_existing(self):
        try:
            posix_ipc.unlink_semaphore(self.sem_balloon_name)
        except posix_ipc.ExistentialError:
            pass
        try:
            old_shm = posix_ipc.SharedMemory(self.name_balloon)
            old_shm.unlink()
        except posix_ipc.ExistentialError:
            pass

        try:
            posix_ipc.unlink_semaphore(self.sem_image_name)
        except posix_ipc.ExistentialError:
            pass
        try:
            old_shm = posix_ipc.SharedMemory(self.name_image)
            old_shm.unlink()
        except posix_ipc.ExistentialError:
            pass

    def cleanup(self):
        print("\n[Cleanup] Starting resource cleanup...")
        
        # Define cleanup order and success messages
        cleanup_sequence = [
            (self.mm_balloon, 'close', "Balloon memory map"),
            (self.mm_image, 'close', "Image memory map"),
            (self.sem_balloon, 'release', "Balloon semaphore release"),
            (self.sem_image, 'release', "Image semaphore release"), 
            (self.sem_balloon, 'close', "Balloon semaphore close"),
            (self.sem_image, 'close', "Image semaphore close"),
            (self.shm_balloon, 'unlink', "Balloon shared memory unlink"),
            (self.shm_image, 'unlink', "Image shared memory unlink")
        ]

        success_count = 0
        for resource, method, description in cleanup_sequence:
            if resource:
                try:
                    getattr(resource, method)()
                    print(f"✓ Successfully {method} {description}")
                    success_count += 1
                except Exception as e:
                    print(f"✗ Failed to {method} {description}: {str(e)}")
            else:
                print(f"⚠ {description} was None (already cleaned up?)")

        # Clear references
        self.__dict__.update({
            'mm_balloon': None,
            'shm_balloon': None,
            'mm_image': None,
            'shm_image': None,
            'sem_balloon': None,
            'sem_image': None
        })
        print("✓ Cleared all internal references")

        # Summary
        total_ops = len(cleanup_sequence)
        print(f"\n[Cleanup Complete] {success_count}/{total_ops} operations successful")
        if success_count == total_ops:
            print("✓ Perfect cleanup - all resources released")
        elif success_count > total_ops/2:
            print("⚠ Partial cleanup - some resources may linger")
        else:
            print("✗ Major cleanup issues - recommend system check")

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.cleanup()
    
    def signal_handler(self, signum, frame):
        self.cleanup()
        os._exit(1)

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
            
            # Change if you want to decrease quality of gui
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


class FrameProcessor:
    """GPU-accelerated frame processing class"""
    def __init__(self, model, buffer_size=4):
        self.model = model
        self.buffer_size = buffer_size
        self.frame_queue = Queue(maxsize=buffer_size)
        self.result_queue = Queue(maxsize=buffer_size)
        self.processing_thread = None
        self.running = False
        
        # Ensure model is using GPU
        self.device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')
        print(f"Using device: {self.device}")
        if self.device.type == 'cuda':
            # Boost CUDA performance
            torch.backends.cudnn.benchmark = True
            torch.backends.cudnn.deterministic = False
    
    def start(self):
        """Start the processing thread"""
        self.running = True
        self.processing_thread = threading.Thread(target=self._process_frames)
        self.processing_thread.daemon = True
        self.processing_thread.start()
    
    def stop(self):
        """Stop the processing thread"""
        self.running = False
        if self.processing_thread:
            self.processing_thread.join(timeout=2.0)
    
    def _process_frames(self):
        """Process frames in a dedicated thread"""
        while self.running:
            try:
                frame = self.frame_queue.get(timeout=1.0)
                
                # Convert frame to GPU tensor if using CUDA
                if self.device.type == 'cuda' and isinstance(frame, np.ndarray):
                    # Process on GPU
                    with torch.cuda.amp.autocast():
                        results = self.model.track(
                            frame,
                            persist=True,
                            show_labels=True,
                            show_conf=True,
                            tracker="bytetrack.yaml",
                            conf=0.4,  # Slightly lowered to detect more
                            iou=0.45,
                            augment=True,  # Enable test-time augmentation
                            verbose=False
                        )
                else:
                    # Fall back to CPU processing
                    results = self.model.track(
                        frame,
                        persist=True,
                        show_labels=False,
                        show_conf=False,
                        tracker="bytetrack.yaml",
                        conf=0.5,
                        iou=0.5
                    )
                    print("WHAT")
                
                self.result_queue.put((frame, results))
                self.frame_queue.task_done()
            except Exception as e:
                print(f"Error in frame processing: {str(e)}")
    
    def add_frame(self, frame):
        """Add a frame to the processing queue"""
        try:
            self.frame_queue.put(frame, block=False)
            return True
        except:
            return False
    
    def get_result(self, block=True, timeout=1.0):
        """Get a processed frame result"""
        try:
            return self.result_queue.get(block=block, timeout=timeout)
        except:
            return None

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
                        
                        cv2.putText(frame,f"{color_label} id={track_id} x={(x1+x2)/2} y={(y1+y2)/2}",(x1,y1-5),cv2.FONT_HERSHEY_SIMPLEX,0.5,color,2)
            
            # Write data to shared memory
            if track_history:
                shm_manager.write_balloon_data(track_history)
            
            # Write processed image to shared memory
            shm_manager.write_image_data(frame)

            cv2.imshow("Enhanced Balloon Tracking", frame)
            
            if cv2.waitKey(1) & 0xFF == ord('q'):
                break
    
    cap.release()
    cv2.destroyAllWindows()



def main():
    parser = argparse.ArgumentParser(description="Balloon tracker (YOLO) publishing to POSIX shared memory")
    parser.add_argument("--model", default="models/11vn_best.pt", help="path to YOLO weights")
    parser.add_argument("--source", default=0, help="camera index or video path")
    args = parser.parse_args()
    model_path = args.model
    video_source = int(args.source) if str(args.source).isdigit() else args.source
    improve_balloon_tracking(model_path, video_source)

if __name__ == "__main__":
    main()
