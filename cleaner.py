#!/usr/bin/env python3
import posix_ipc
import sys

def system_cleanup():
    resources = [
        ("BalloonTrackingData", "sem"),
        ("BalloonTrackingData", "shm"),
        ("ProcessedImageData", "sem"),
        ("ProcessedImageData", "shm")
    ]
    
    cleaned = 0
    for name, typ in resources:
        try:
            if typ == "sem":
                posix_ipc.unlink_semaphore(f"{name}_sem")
            else:
                posix_ipc.SharedMemory(name).unlink()
            print(f"✓ Cleaned {name} {typ}")
            cleaned += 1
        except posix_ipc.ExistentialError:
            print(f"⚠ {name} {typ} not found")
    
    print(f"\nTotal cleaned: {cleaned}/{len(resources)}")
    if cleaned > 0:
        print("Warning: Lingering resources were found and removed")

if __name__ == "__main__":
    print("=== IPC Resource Cleaner ===")
    system_cleanup()