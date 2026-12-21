"""
Finds the face in a photo from the robot's camera, and tells how far to move the head up, down,
left or right when that face is too close to an edge (used by "what do you see?" and
"look around", POST /face).

YuNet, a tiny face detector that runs in OpenCV on the CPU (about 10 ms a photo), finds whole faces
and those at least about half in the picture. Its model is face_detection_yunet_2023mar.onnx, next to
this file (from https://github.com/opencv/opencv_zoo, MIT license).

The last resort, when no face is found: RTMO, a body pose detector (on the CPU, in ONNX Runtime:
OpenCV can load it too, but crashes the whole server on some photos), finds a person's shoulders, and find_head works out where the head must be, also when it's outside
the photo. Its model is pose_rtmo-s_640x640.onnx, next to this file (from https://github.com/open-mmlab/mmpose,
projects/rtmo, Apache 2.0 license); it's not in the repo: README.md, Step 3 downloads it.
"""

from pathlib import Path
from threading import Lock

import numpy as np

MODEL_FILE = Path(__file__).resolve().parent / "face_detection_yunet_2023mar.onnx"
MIN_SCORE = 0.5    # how sure YuNet must be that it's a face (0-1)
MIN_WIDTH = 0.05   # smaller faces (part of the photo's width) don't count: pictures on the wall, reflections
EDGE = 0.10        # a face reaching into this part of the photo's height or width at any edge is too close
PAD = 1 / 3        # black border all around, part of the height and width: YuNet then sees a cut-off face as a
                   # whole one that's partly covered, and tells where all of it is

POSE_FILE = Path(__file__).resolve().parent / "pose_rtmo-s_640x640.onnx"
POSE_SIZE = 640          # the photo size RTMO takes
POSE_MIN_SCORE = 0.4     # how sure RTMO must be that it's a person (0-1; at 0.3: many more false alarms)...
SHOULDER_MIN_SCORE = 0.2 # ...and of each shoulder: low, as it's never sure of a body without a head
NOSE_MIN_SCORE = 0.5     # ...and of the nose, to use it instead of the shoulders
MIN_SHOULDERS = 0.08     # people with narrower shoulders (part of the photo's width) are too far away
HEAD_ABOVE = 0.6         # the face's middle is this far above the shoulders' middle, in shoulder widths...
HEAD_HALF = 0.3          # ...and reaches this far from there in every direction
MAX_OFFSET = 1.5         # never send the head further than this (photo heights / widths from the middle)
NOSE, SHOULDERS = 0, (5, 6)   # RTMO's numbers for them (COCO keypoints)

_detector = None
_pose = None
_lock = Lock()     # one photo at a time: the detector keeps the photo size


def _detect(img, pad: tuple):
    """The faces in img as [(x, y, w, h)], in pixels; x and y can be outside the photo for a cut-off face.
    pad: the black border's (height, width), (0, 0) = none."""
    import cv2
    global _detector
    if any(pad):
        img = cv2.copyMakeBorder(img, pad[0], pad[0], pad[1], pad[1], cv2.BORDER_CONSTANT, value=(0, 0, 0))
    with _lock:
        if _detector is None:
            _detector = cv2.FaceDetectorYN.create(str(MODEL_FILE), "", (320, 320), MIN_SCORE)
        _detector.setInputSize((img.shape[1], img.shape[0]))
        _, found = _detector.detect(img)
    return [] if found is None else [(float(f[0]) - pad[1], float(f[1]) - pad[0], float(f[2]), float(f[3])) for f in found]


def find_face(jpeg: bytes):
    """The biggest face in the photo as (top, bottom, left, right), parts of the photo's height and
    width from its top left corner (below 0 or above 1 = cut off there); None = no face. Raises if OpenCV or its model is missing,
    or the photo can't be read."""
    import cv2
    img = cv2.imdecode(np.frombuffer(jpeg, dtype=np.uint8), cv2.IMREAD_COLOR)
    if img is None:
        raise ValueError("can't read the photo")
    height, width = img.shape[:2]
    for pad in ((int(height * PAD), int(width * PAD)), (0, 0)):   # some cut-off faces are only found without the border
        faces = [f for f in _detect(img, pad) if f[2] >= MIN_WIDTH * width]
        if faces:
            x, y, w, h = max(faces, key=lambda f: f[2] * f[3])
            return y / height, (y + h) / height, x / width, (x + w) / width
    return None


def offsets(top: float, bottom: float, left: float, right: float):
    """(up, left): how far the face's middle is from the photo's middle, as parts of its height and width
    (+ = above, + = to the left), if the face is too close to any edge; (0, 0) = it's fine where it is."""
    def near(start, end):
        # a face so close that it nearly fills the photo is fine: moving would only cut it off
        fills = 0 < start < EDGE and 1 - EDGE < end < 1
        return (start < EDGE or end > 1 - EDGE) and not fills
    if not near(top, bottom) and not near(left, right):
        return 0.0, 0.0
    return tuple(max(-MAX_OFFSET, min(MAX_OFFSET, 0.5 - (start + end) / 2))
                 for start, end in ((top, bottom), (left, right)))


def find_head(jpeg: bytes):
    """Where the head of the biggest person in the photo is, worked out from the shoulders:
    (top, bottom, left, right) of the face, as in find_face; None = nobody whose two shoulders can be seen. Raises like find_face."""
    import cv2
    global _pose
    img = cv2.imdecode(np.frombuffer(jpeg, dtype=np.uint8), cv2.IMREAD_COLOR)
    if img is None:
        raise ValueError("can't read the photo")
    height, width = img.shape[:2]
    scale = POSE_SIZE / max(height, width)
    small = cv2.resize(img, (round(width * scale), round(height * scale)))
    square = np.full((POSE_SIZE, POSE_SIZE, 3), 114, np.uint8)   # grey where the photo doesn't reach
    square[:small.shape[0], :small.shape[1]] = small
    with _lock:
        if _pose is None:
            import onnxruntime   # imported here: only needed as the last resort
            _pose = onnxruntime.InferenceSession(str(POSE_FILE), providers=["CPUExecutionProvider"])
        people, points = _pose.run(["dets", "keypoints"],
                                   {"input": square.transpose(2, 0, 1)[None].astype(np.float32)})
    best = None
    for person, body in zip(people.reshape(-1, 5), points.reshape(-1, 17, 3)):
        a, b = body[SHOULDERS[0]], body[SHOULDERS[1]]
        if person[4] < POSE_MIN_SCORE or min(a[2], b[2]) < SHOULDER_MIN_SCORE:
            continue
        shoulders = float(np.hypot(*(a[:2] - b[:2]))) / scale
        if shoulders < MIN_SHOULDERS * width or (best and shoulders <= best[0]):
            continue
        if body[NOSE][2] >= NOSE_MIN_SCORE:   # the head is in the photo after all (e.g. seen from the side)
            x, y = body[NOSE][:2] / scale
        else:
            x, y = (a[:2] + b[:2]) / 2 / scale
            y -= HEAD_ABOVE * shoulders
        best = (shoulders, float(x), float(y))
    if best is None:
        return None
    shoulders, x, y = best
    half = HEAD_HALF * shoulders
    return (y - half) / height, (y + half) / height, (x - half) / width, (x + half) / width
