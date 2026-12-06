# Texture threshold calibration tool
#
# Step to a frame, label it with a number key, press s to save the frame
# and its texture percentiles to a tab-separated log.
#
# Keys:
#   p      pause / unpause
#   n      step one frame (while paused)
#   1..4   set label (wall_bright, textured_bright, wall_dim, textured_dim)
#   s      start a 3 s countdown, then save the frame + percentiles to the log
#   q      quit

import cv2
import numpy as np
import os
import time

# Constants
FLOW_WIDTH = 320
TEX_THRESH = 6.5e-5                 # placeholder until calibrated (only affects the overlay)
SAVE_DIR = "data/calibration"
LOG_PATH = f"{SAVE_DIR}/texture_log.tsv"
SAVE_DELAY = 3.0                  # seconds between pressing s and the save

# number keys -> labels (match the rows of the calibration sheet)
LABELS = {
    ord("1"): "wall_bright",
    ord("2"): "textured_bright",
    ord("3"): "wall_dim",
    ord("4"): "textured_dim",
}

# ---------- helpers ----------
def draw_flow_arrows(img, mag, ang, step=16, scale=3.0, min_mag=0.5,
                     color=(0, 255, 0), thickness=1):
    h, w = mag.shape
    sx = img.shape[1] / w
    sy = img.shape[0] / h
    for y in range(step // 2, h, step):
        for x in range(step // 2, w, step):
            m = mag[y, x]
            if m < min_mag:
                continue
            a = ang[y, x]
            x0, y0 = int(x * sx), int(y * sy)
            x1 = int((x + m * np.cos(a) * scale) * sx)
            y1 = int((y + m * np.sin(a) * scale) * sy)
            cv2.arrowedLine(img, (x0, y0), (x1, y1), color, thickness,
                            line_type=cv2.LINE_AA, tipLength=0.3)
    return img

def to_small_gray(frame):
    h, w = frame.shape[:2]
    small = cv2.resize(frame, (FLOW_WIDTH, int(h * FLOW_WIDTH / w)),
                       interpolation=cv2.INTER_AREA)
    return cv2.cvtColor(small, cv2.COLOR_BGR2GRAY)

def texture_mask(gray, thresh):
    eig = cv2.cornerMinEigenVal(gray, blockSize=5, ksize=3)
    return eig > thresh, eig

# ---------- setup ----------
os.makedirs(SAVE_DIR, exist_ok=True)
if not os.path.exists(LOG_PATH):
    with open(LOG_PATH, "w") as f:
        f.write("timestamp\tlabel\tp10\tp50\tp90\tp99\timage\n")

cap = cv2.VideoCapture(0, cv2.CAP_DSHOW)
if not cap.isOpened():
    raise SystemExit("Error: could not open camera.")

ret, frame = cap.read()
if not ret:
    raise SystemExit("Error: could not read first frame.")
prev_gray = to_small_gray(frame)

paused = False
step = False
label = "unlabelled"
vis = frame.copy()
pct = np.zeros(4)
save_at = None                    # time at which the pending save happens

# ---------- loop ----------
while True:
    if not paused or step:
        ret, frame = cap.read()
        if not ret:
            break
        gray = to_small_gray(frame)

        flow = cv2.calcOpticalFlowFarneback(prev_gray, gray, None, 0.5, 3, 15, 3, 5, 1.2, 0)
        mag, ang = cv2.cartToPolar(flow[..., 0], flow[..., 1])

        # mask for the flow uses the PREVIOUS frame (where the vectors start)
        textured, _ = texture_mask(prev_gray, TEX_THRESH)
        mag_masked = np.where(textured, mag, 0)

        # percentiles for the experiment come from the CURRENT frame = the one shown and saved
        _, eig_now = texture_mask(gray, TEX_THRESH)
        pct = np.percentile(eig_now, [10, 50, 90, 99])

        # display: arrows + darken masked areas
        vis = draw_flow_arrows(frame.copy(), mag_masked, ang)
        mask_big = cv2.resize(textured.astype(np.uint8), (vis.shape[1], vis.shape[0]),
                              interpolation=cv2.INTER_NEAREST)
        vis[mask_big == 0] = (vis[mask_big == 0] * 0.4).astype(np.uint8)

        prev_gray = gray
        step = False

    # status text is redrawn every loop so the label updates even while paused
    shown = vis.copy()
    status = "PAUSED" if paused else "LIVE"
    cv2.putText(shown, f"{status} | label: {label}", (10, 25),
                cv2.FONT_HERSHEY_SIMPLEX, 0.6, (255, 255, 255), 1, cv2.LINE_AA)
    cv2.putText(shown, "p10 %.2e  p50 %.2e  p90 %.2e  p99 %.2e" % tuple(pct), (10, 50),
                cv2.FONT_HERSHEY_SIMPLEX, 0.5, (255, 255, 255), 1, cv2.LINE_AA)
    # countdown for a pending save; save once it runs out
    if save_at is not None:
        remaining = save_at - time.time()
        if remaining > 0:
            cv2.putText(shown, f"saving in {remaining:.1f}s", (10, 85),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.8, (0, 255, 255), 2, cv2.LINE_AA)
        else:
            stamp = time.strftime("%Y%m%d_%H%M%S")
            img_name = f"{stamp}_{label}.png"
            cv2.imwrite(f"{SAVE_DIR}/{img_name}", frame)                      # raw image measured
            cv2.imwrite(f"{SAVE_DIR}/{stamp}_{label}_overlay.png", vis)      # with mask + arrows
            with open(LOG_PATH, "a") as f:
                f.write(f"{stamp}\t{label}\t" + "\t".join(f"{v:.3e}" for v in pct)
                        + f"\t{img_name}\n")
            print(f"saved {img_name}: {pct}")
            save_at = None

    cv2.imshow("texture calibration", shown)

    key = cv2.waitKey(1) & 0xFF
    if key == ord("p"):
        paused = not paused              # freeze / unfreeze
    elif key == ord("n"):
        step = True                      # advance one frame while paused
    elif key in LABELS:
        label = LABELS[key]              # choose what you're measuring
    elif key == ord("s"):
        save_at = time.time() + SAVE_DELAY   # start countdown
        paused = False                       # keep frames fresh while you move away
    elif key == ord("q"):
        break

cap.release()
cv2.destroyAllWindows()
