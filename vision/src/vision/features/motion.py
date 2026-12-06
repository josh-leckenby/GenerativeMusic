# Hello this will hold the first vision feature

import cv2
import numpy as np

# Constants
FLOW_WIDTH = 320
TEX_THRESH = 6.5e-5     # set from motionCalibration.py results

# Helpers
def draw_flow_arrows(img, mag, ang, step=16, scale=3.0, min_mag=0.5,
                     color=(0, 255, 0), thickness=1):
    """Draw flow arrows from polar flow (output of cv2.cartToPolar).

    mag, ang – arrays of shape (h, w); ang in radians
    """
    h, w = mag.shape
    sx = img.shape[1] / w          # scale from flow-field pixels to image pixels
    sy = img.shape[0] / h

    for y in range(step // 2, h, step):
        for x in range(step // 2, w, step):
            m = mag[y, x]
            if m < min_mag:        # skip small (noise) vectors
                continue
            a = ang[y, x]
            x0, y0 = int(x * sx), int(y * sy)
            x1 = int((x + m * np.cos(a) * scale) * sx)
            y1 = int((y + m * np.sin(a) * scale) * sy)
            cv2.arrowedLine(img, (x0, y0), (x1, y1), color, thickness,
                            line_type=cv2.LINE_AA, tipLength=0.3)
    return img

def to_small_grey(frame):
    h, w = frame.shape[:2]
    small = cv2.resize(frame, (FLOW_WIDTH, int(h * FLOW_WIDTH / w)),
                       interpolation=cv2.INTER_AREA)
    return cv2.cvtColor(small, cv2.COLOR_BGR2GRAY)

def texture_mask(grey, thresh):
    eig = cv2.cornerMinEigenVal(grey, blockSize=5, ksize=3)
    return eig > thresh, eig


input_path = r"C:\Users\FinnZ\OneDrive\Documents\Uni\Year3\Third Year Project\GenerativeMusic\vision\src\vision\testVideos\trees1.mp4"
cap = cv2.VideoCapture(0)        # 0 = webcam, or input_path for the video file

if not cap.isOpened():
    raise SystemExit("Error: could not open video source.")

# Reading the first frame
ret, frame1 = cap.read()
if not ret:
    raise SystemExit("Error: could not read first frame.")
# Convert to grey scale
prvs = to_small_grey(frame1)

paused = False

while True:
    if not paused:
        ret, frame2 = cap.read()
        if not ret:
            break                                   # end of video / camera dropped
        grey = to_small_grey(frame2)

        # Optical flow is now calculated
        flow = cv2.calcOpticalFlowFarneback(prvs, grey, None, 0.5, 3, 15, 3, 5, 1.2, 0)

        # Compute magnitude and angle of 2D vector
        mag, ang = cv2.cartToPolar(flow[..., 0], flow[..., 1])

        # --- texture mask (computed on the PREVIOUS frame, same size as flow) ---
        textured, eig = texture_mask(prvs, TEX_THRESH)

        # zero out untrustworthy vectors so they're ignored everywhere downstream
        mag_masked = np.where(textured, mag, 0)

        energy = float(mag_masked[textured].mean()) if textured.any() else 0.0
        confidence = float(textured.mean())          # fraction of frame that's measurable (of high enough texture)

        vis = draw_flow_arrows(frame2.copy(), mag_masked, ang)

        cv2.putText(vis, f"energy {energy:.2f}  conf {confidence:.2f}", (10, 25),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.6, (255, 255, 255), 1, cv2.LINE_AA)

        cv2.imshow("flow", vis)
        prvs = grey

    key = cv2.waitKey(1) & 0xFF
    if key == ord("p"):
        paused = not paused      # freeze / unfreeze
    elif key == ord("q"):
        break

cap.release()
cv2.destroyAllWindows()
