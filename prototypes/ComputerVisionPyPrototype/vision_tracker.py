
import cv2
import json
import time
import os

from ultralytics import YOLO
from pythonosc.udp_client import SimpleUDPClient


# --------------------------------------------------
# CONFIGURATION
# --------------------------------------------------

INPUT_VIDEO = r"C:\Users\FinnZ\OneDrive\Documents\Uni\Year3\Third Year Project\ComputerVisionPyPrototype\SampleVideos\birds1.mp4"

OUTPUT_DIR = r"C:\Users\FinnZ\OneDrive\Documents\Uni\Year3\Third Year Project\ComputerVisionPyPrototype\OutputTracking"

VIDEO_NAME = os.path.splitext(os.path.basename(INPUT_VIDEO))[0]

OUTPUT_VIDEO = os.path.join(OUTPUT_DIR, VIDEO_NAME + "_tracking.mp4")
TRACKING_DATA = os.path.join(OUTPUT_DIR, VIDEO_NAME + "_tracking.jsonl")
CACHE_FILE = os.path.join(OUTPUT_DIR, VIDEO_NAME + "_cache.json")


# YOLO settings
MODEL_PATH = "yolo11n.pt"
CONFIDENCE = 0.1
TRACKER = "bytetrack.yaml"
CLASSES = [14]
IMAGE_SIZE = 960

# OSC settings
OSC_IP = "127.0.0.1"
OSC_PORT = 9000


# --------------------------------------------------
# CACHE VALIDATION
# --------------------------------------------------

def get_cache_metadata():

    file_stats = os.stat(INPUT_VIDEO)

    return {
        "input_path": os.path.abspath(INPUT_VIDEO),
        "input_size": file_stats.st_size,
        "input_modified": file_stats.st_mtime_ns,

        "model": MODEL_PATH,
        "confidence": CONFIDENCE,
        "tracker": TRACKER,
        "classes": CLASSES,
        "image_size": IMAGE_SIZE
    }


def cache_is_valid():

    if not (
        os.path.exists(OUTPUT_VIDEO)
        and os.path.exists(TRACKING_DATA)
        and os.path.exists(CACHE_FILE)
    ):
        return False

    try:
        with open(CACHE_FILE, "r") as f:
            saved_metadata = json.load(f)

        current_metadata = get_cache_metadata()

        return saved_metadata == current_metadata

    except (OSError, json.JSONDecodeError):
        return False


# --------------------------------------------------
# PREPROCESSING
# --------------------------------------------------

def preprocess_video():

    print("\nStarting video preprocessing...")

    model = YOLO(MODEL_PATH)

    video_cap = cv2.VideoCapture(INPUT_VIDEO)

    if not video_cap.isOpened():
        raise RuntimeError("Couldn't open input video")

    fps = video_cap.get(cv2.CAP_PROP_FPS)
    width = int(video_cap.get(cv2.CAP_PROP_FRAME_WIDTH))
    height = int(video_cap.get(cv2.CAP_PROP_FRAME_HEIGHT))

    if fps <= 0:
        raise RuntimeError("Invalid video FPS")

    fourcc = cv2.VideoWriter_fourcc(*"mp4v")

    video_writer = cv2.VideoWriter(
        OUTPUT_VIDEO,
        fourcc,
        fps,
        (width, height)
    )

    if not video_writer.isOpened():
        raise RuntimeError("Couldn't create output video")

    frame_index = 0

    try:
        with open(TRACKING_DATA, "w") as data_file:

            while True:

                ret, frame = video_cap.read()

                if not ret:
                    break

                # Run YOLO tracking
                results = model.track(
                    frame,
                    persist=True,
                    conf=CONFIDENCE,
                    tracker=TRACKER,
                    classes=CLASSES,
                    imgsz=IMAGE_SIZE,
                    verbose=False
                )

                result = results[0]

                frame_tracks = []

                if (
                    result.boxes is not None
                    and result.boxes.id is not None
                ):

                    boxes = result.boxes.xywh.cpu().tolist()
                    track_ids = result.boxes.id.int().cpu().tolist()
                    class_ids = result.boxes.cls.int().cpu().tolist()

                    for box, track_id, class_id in zip(
                        boxes, track_ids, class_ids
                    ):

                        x_center, y_center, box_w, box_h = box

                        frame_tracks.append({
                            "id": int(track_id),
                            "class": str(result.names[class_id]),
                            "x": round(x_center / width, 4),
                            "y": round(y_center / height, 4)
                        })

                # Save tracking data for this frame
                data_file.write(json.dumps(frame_tracks) + "\n")

                # Annotate and save video frame
                annotated_frame = result.plot()
                video_writer.write(annotated_frame)

                frame_index += 1

                if frame_index % 100 == 0:
                    print(f"Processed {frame_index} frames")

    finally:
        video_cap.release()
        video_writer.release()

    # Only mark the cache as valid after successful preprocessing
    metadata = get_cache_metadata()

    with open(CACHE_FILE, "w") as f:
        json.dump(metadata, f, indent=4)

    print(f"Preprocessing complete: {frame_index} frames")


# --------------------------------------------------
# PLAYBACK + OSC
# --------------------------------------------------


def playback_video():

    print("\nStarting looping playback...")

    osc = SimpleUDPClient(OSC_IP, OSC_PORT)

    playback_cap = cv2.VideoCapture(OUTPUT_VIDEO)

    if not playback_cap.isOpened():
        raise RuntimeError("Couldn't open processed video")

    fps = playback_cap.get(cv2.CAP_PROP_FPS)

    if fps <= 0:
        raise RuntimeError("Invalid playback FPS")

    frame_duration = 1.0 / fps

    window_name = "Vision Tracker Playback"
    cv2.namedWindow(window_name, cv2.WINDOW_NORMAL)

    frame_index = 0
    start_time = time.perf_counter()

    try:
        with open(TRACKING_DATA, "r") as data_file:

            while True:

                ret, frame = playback_cap.read()

                # Reached end of video: restart both video and data
                if not ret:

                    playback_cap.set(cv2.CAP_PROP_POS_FRAMES, 0)
                    data_file.seek(0)

                    frame_index = 0
                    start_time = time.perf_counter()

                    continue

                line = data_file.readline()

                if not line:
                    playback_cap.set(cv2.CAP_PROP_POS_FRAMES, 0)
                    data_file.seek(0)

                    frame_index = 0
                    start_time = time.perf_counter()

                    continue

                frame_tracks = json.loads(line)

                # Schedule frame using original FPS
                target_time = start_time + frame_index * frame_duration

                remaining = target_time - time.perf_counter()

                if remaining > 0:
                    time.sleep(remaining)

                # Send OSC messages
                for track in frame_tracks:

                    osc.send_message(
                        "/track",
                        [
                            track["id"],
                            track["class"],
                            float(track["x"]),
                            float(track["y"])
                        ]
                    )

                cv2.imshow(window_name, frame)

                frame_index += 1

                # Q key or window closed
                key = cv2.waitKey(1) & 0xFF

                if key == ord("q"):
                    break

                if cv2.getWindowProperty(
                    window_name,
                    cv2.WND_PROP_VISIBLE
                ) < 1:
                    break

    finally:
        playback_cap.release()
        cv2.destroyAllWindows()

    print("Playback stopped")



# --------------------------------------------------
# MAIN
# --------------------------------------------------

os.makedirs(OUTPUT_DIR, exist_ok=True)

if cache_is_valid():

    print("\nFound valid preprocessing cache.")
    print("Skipping YOLO preprocessing.")

else:

    print("\nNo valid cache found.")
    print("Preprocessing required.")

    preprocess_video()


playback_video()
