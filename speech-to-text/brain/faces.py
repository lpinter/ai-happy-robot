"""
Finds the face in a photo from the robot's camera, and tells how far to move the head up or down
when that face is too close to the top or bottom edge (used by "what do you see?" and
"look around", POST /face).

YuNet, a tiny face detector that runs in OpenCV on the CPU (about 10 ms a photo), finds whole faces
and those at least about half in the picture. Its model is face_detection_yunet_2023mar.onnx, next to
this file (from https://github.com/opencv/opencv_zoo, MIT license).
"""

from pathlib import Path
from threading import Lock

import numpy as np

MODEL_FILE = Path(__file__).resolve().parent / "face_detection_yunet_2023mar.onnx"
MIN_SCORE = 0.5    # how sure YuNet must be that it's a face (0-1)
MIN_WIDTH = 0.05   # smaller faces (part of the photo's width) don't count: pictures on the wall, reflections
EDGE = 0.10        # a face reaching into this part of the photo's height at the top or bottom is too close
PAD = 1 / 3        # black border above and below, part of the height: YuNet then sees a cut-off face as a
                   # whole one that's partly covered, and tells where all of it is

_detector = None
_lock = Lock()     # one photo at a time: the detector keeps the photo size


def _detect(img, pad: int):
    """The faces in img as [(x, y, w, h)], in pixels; y can be outside the photo for a cut-off face."""
    import cv2
    global _detector
    if pad:
        img = cv2.copyMakeBorder(img, pad, pad, 0, 0, cv2.BORDER_CONSTANT, value=(0, 0, 0))
    with _lock:
        if _detector is None:
            _detector = cv2.FaceDetectorYN.create(str(MODEL_FILE), "", (320, 320), MIN_SCORE)
        _detector.setInputSize((img.shape[1], img.shape[0]))
        _, found = _detector.detect(img)
    return [] if found is None else [(float(f[0]), float(f[1]) - pad, float(f[2]), float(f[3])) for f in found]


def find_face(jpeg: bytes):
    """The biggest face in the photo as (top, bottom), parts of the photo's height from its top edge
    (below 0 or above 1 = cut off there); None = no face. Raises if OpenCV or its model is missing,
    or the photo can't be read."""
    import cv2
    img = cv2.imdecode(np.frombuffer(jpeg, dtype=np.uint8), cv2.IMREAD_COLOR)
    if img is None:
        raise ValueError("can't read the photo")
    height, width = img.shape[:2]
    for pad in (int(height * PAD), 0):   # some cut-off faces are only found without the border
        faces = [f for f in _detect(img, pad) if f[2] >= MIN_WIDTH * width]
        if faces:
            _, y, _, h = max(faces, key=lambda f: f[2] * f[3])
            return y / height, (y + h) / height
    return None


def offset(top: float, bottom: float) -> float:
    """How far the face's middle is from the photo's middle, as a part of its height (+ = above it),
    if the face is too close to the top or bottom edge; 0 = it's fine where it is."""
    if top >= EDGE and bottom <= 1 - EDGE:
        return 0.0
    if top < EDGE and bottom > 1 - EDGE and top > 0 and bottom < 1:
        return 0.0                       # so close that it fills the photo: moving would only cut it off
    return 0.5 - (top + bottom) / 2
