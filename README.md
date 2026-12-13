# Teknofest Autonomous Turret

Balloon-tracking vision system for a Teknofest autonomous turret. A YOLO model detects and tracks balloons from a camera feed, and the results are passed to other processes through POSIX shared memory. A Qt desktop app shows the live annotated video and the tracked targets.

> Linux/macOS only. The shared-memory IPC uses POSIX APIs (`posix_ipc`, `shm_open`). Windows would need a different transport.

## How it fits together
```
camera ──> python/tracker_*.py (YOLO + tracking)
              │  writes JSON tracks      -> shared memory "BalloonTrackingData"
              │  writes processed frames -> shared memory "ProcessedImageData" (+ semaphore)
              ▼
     cpp/ipc_receiver   (prints the tracks)
     qt_gui             (live video + target list)
```

## Layout
| Path | What it is |
|---|---|
| `python/tracker_basic.py` | Tracker that publishes balloon tracks only |
| `python/tracker_with_image_stream.py` | Tracker that also streams annotated frames to the GUI |
| `python/ipc_cleanup.py` | Removes leftover shared memory/semaphores after a crash |
| `cpp/ipc_receiver/` | Minimal C++ reader of the tracking data |
| `cpp/yolo_inference/` | C++ (LibTorch) YOLO inference demo using the TorchScript model |
| `qt_gui/` | Qt 6 app that displays the video and tracks |
| `models/` | Weights go here (download from Releases) |

## Running it
1. Download the weights from Releases into `models/`.
2. `pip install ultralytics opencv-python numpy posix_ipc`
3. Start a tracker:
   ```bash
   python python/tracker_with_image_stream.py --model models/11vn_best.pt --source 0
   ```
4. In another terminal, read the data:
   ```bash
   g++ cpp/ipc_receiver/receiver.cpp -o receiver -lrt   # needs nlohmann-json
   ./receiver
   ```
   or build the GUI:
   ```bash
   cmake -S qt_gui -B build && cmake --build build   # needs Qt6 and nlohmann-json
   ./build/BalloonTracker
   ```
5. If a run crashes and the next one fails to start, run `python python/ipc_cleanup.py`.

C++ inference demo: `LIBTORCH_PATH=/path/to/libtorch cmake -S cpp/yolo_inference -B build-yolo`, then run it with the path to the `.torchscript` file.

## Models
YOLO11-nano is the default. YOLO11-small and YOLOv8-nano are included for comparison.
