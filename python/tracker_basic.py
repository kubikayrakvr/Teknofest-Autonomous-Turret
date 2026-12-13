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

class SharedMemoryManager:
    def __init__(self, name="BalloonTrackingData", size=4096):
        self.name = name
        self.size = size
        self.shm = None
        self.mm = None
        # Register cleanup handlers
        atexit.register(self.cleanup)
        signal.signal(signal.SIGTERM, self.signal_handler)
        signal.signal(signal.SIGINT, self.signal_handler)

    def signal_handler(self, signum, frame):
        self.cleanup()
        os._exit(1)

    def __enter__(self):
        try:
            # Try to unlink any existing memory first
            try:
                old_shm = posix_ipc.SharedMemory(self.name)
                old_shm.unlink()
            except:
                pass
            
            self.shm = posix_ipc.SharedMemory(self.name, posix_ipc.O_CREX, size=self.size)
            self.mm = mmap.mmap(self.shm.fd, self.shm.size)
            os.close(self.shm.fd)
            return self
        except Exception as e:
            self.cleanup()
            raise RuntimeError(f"Failed to create shared memory: {str(e)}")

    def cleanup(self):
        if hasattr(self, 'mm') and self.mm:
            self.mm.close()
        if hasattr(self, 'shm') and self.shm:
            try:
                self.shm.unlink()
            except:
                pass
            try:
                self.shm.close_fd()
            except:
                pass

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.cleanup()
    
    def write_data(self, track_history):
        """Write tracking data to shared memory"""
        if not self.mm:
            raise RuntimeError("Shared memory not initialized")
            
        data = {
            'balloons': [
                {
                    'id': tid,
                    'color': info['color'],
                    'x1': info['points'][-1][0] if info['points'] else 0,  # Changed from 'x' to 'x1'
                    'y1': info['points'][-1][1] if info['points'] else 0,  # Changed from 'y' to 'y1'
                    'x2': info['points'][-1][2] if info['points'] else 0,  # Added x2
                    'y2': info['points'][-1][3] if info['points'] else 0   # Added y2
                }
                for tid, info in track_history.items()
            ]
        }
        json_str = json.dumps(data).encode('utf-8')
        
        # Ensure data fits (4 bytes for length + JSON)
        if len(json_str) + 4 > self.size:
            raise ValueError("Data too large for shared memory")
        
        # Write to shared memory
        self.mm.seek(0)
        self.mm.write(struct.pack('I', len(json_str)))  # Write length first
        self.mm.write(json_str)                         # Then JSON data
        self.mm.flush()                                # Make sure it's written

def improve_balloon_tracking(model_path, video_source=0):
    """Enhanced balloon detection and tracking with color-based filtering"""
    # Load the YOLOv8 model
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
                shm_manager.write_data(track_history)
            
            # Display results
            annotated_frame = results[0].plot()
            combined_frame = cv2.addWeighted(frame, 0.7, annotated_frame, 0.3, 0)
            cv2.imshow("Enhanced Balloon Tracking", combined_frame)
            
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
