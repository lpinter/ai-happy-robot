"""Plays Kokoro voices on this PC, to hear how they sound: make test-voice

  --voice "af_bella bm"   voice names, or the start of them (bm = all British men); default: all English ones
  --robot furby           the voice and speed from this robot's robot.json (when no --voice is given)
  --text "..."            what to say (default: a short introduction)
  --speed 1.1             speaking speed
  --no-play               only make the speech, don't play it

The server isn't needed. A voice that isn't on this PC yet is downloaded once (about 0.5 MB each).
Ctrl+C stops.
"""
import argparse
import json
import os
import sys
import tempfile
import time
import warnings
from pathlib import Path

REPO = "hexgrad/Kokoro-82M"
RATE = 24000                          # Kokoro's output rate
SENTENCE_SPLIT = r"(?<=[.!?])\s+|\n+"   # sentences and the pause between them: as in stt_server.py
SENTENCE_GAP_S = 0.35
ROBOTS = Path(__file__).resolve().parent.parent / "speech-to-text" / "robots"

# Kokoro's English voices. First letter: a = American, b = British; second: f = female, m = male.
VOICES = """
af_heart af_alloy af_aoede af_bella af_jessica af_kore af_nicole af_nova af_river af_sarah af_sky
am_adam am_echo am_eric am_fenrir am_liam am_michael am_onyx am_puck am_santa
bf_alice bf_emma bf_isabella bf_lily
bm_daniel bm_fable bm_george bm_lewis
""".split()


def describe(voice: str) -> str:
    return f"{'American' if voice[0] == 'a' else 'British'}, {'female' if voice[1] == 'f' else 'male'}"


def pick_voices(wanted: str) -> list:
    picked = []
    for name in wanted.replace(",", " ").lower().split():
        found = [name] if name in VOICES else [v for v in VOICES if v.startswith(name)]
        if not found:
            sys.exit(f"ERROR: no English Kokoro voice '{name}'. Voices:\n  " + "\n  ".join(VOICES))
        picked += [v for v in found if v not in picked]
    return picked


def main() -> None:
    p = argparse.ArgumentParser(description="Play Kokoro voices on this PC")
    p.add_argument("--voice", default="")
    p.add_argument("--robot", default="")
    p.add_argument("--text", default="")
    p.add_argument("--speed", default="")   # text, so an empty SPEED= from make means "default"
    p.add_argument("--no-play", action="store_true")
    args = p.parse_args()

    wanted, speed = args.voice, args.speed
    if args.robot:
        file = ROBOTS / args.robot / "robot.json"
        try:
            robot = json.loads(file.read_text(encoding="utf-8-sig"))
        except (OSError, ValueError) as e:
            sys.exit(f"ERROR: can't read {file}: {e}")
        wanted = wanted or robot.get("voice") or "af_heart"
        speed = speed or robot.get("speed") or ""
    try:
        speed = float(speed or 1.0)
    except ValueError:
        speed = 0.0
    if not 0.5 <= speed <= 2.0:
        sys.exit("ERROR: the speed must be a number from 0.5 to 2, e.g. 1.1")
    voices = pick_voices(wanted) if wanted.strip() else VOICES

    # Everything downloaded already: don't ask huggingface.co again (no internet needed).
    # Must be set before Kokoro is imported.
    cache = Path.home() / ".cache/huggingface/hub" / ("models--" + REPO.replace("/", "--"))
    if all(any(cache.glob(f"snapshots/*/voices/{v}.pt")) for v in voices):
        os.environ.setdefault("HF_HUB_OFFLINE", "1")

    print("Loading Kokoro ...")
    warnings.filterwarnings("ignore")     # harmless PyTorch deprecation warnings
    import numpy as np
    import soundfile as sf
    from kokoro import KPipeline

    pipelines = {}     # by accent; they share one model
    gap = np.zeros(int(SENTENCE_GAP_S * RATE), dtype=np.float32)
    failed = 0
    with tempfile.TemporaryDirectory(prefix="test-voice-", ignore_cleanup_errors=True) as folder:
        for i, voice in enumerate(voices, 1):
            print(f"  {i:2}/{len(voices)}  {voice:<12} {describe(voice)}")
            text = args.text or (f"Hello, I am {voice[3:].capitalize()}! Nice to meet you. "
                                 "What would you like to talk about today?")
            try:
                lang = voice[0]
                if lang not in pipelines:
                    model = next(iter(pipelines.values())).model if pipelines else True
                    # on the CPU, like the server: the graphics memory stays free for the LLM
                    pipelines[lang] = KPipeline(lang_code=lang, repo_id=REPO, model=model, device="cpu")
                parts = [a.numpy() for _, _, a in
                         pipelines[lang](text, voice=voice, speed=speed, split_pattern=SENTENCE_SPLIT)]
            except Exception as e:     # e.g. no internet to download this voice: go on with the next
                print(f"         failed: {type(e).__name__}: {e}")
                failed += 1
                continue
            if not parts:
                sys.exit("ERROR: there is nothing to say in that text")
            audio = np.concatenate([x for part in parts for x in (part, gap)])
            audio *= 0.9 / max(float(np.abs(audio).max()), 1e-6)     # same loudness for every voice
            if args.no_play:
                continue
            import winsound
            wav = os.path.join(folder, f"{voice}.wav")
            sf.write(wav, audio, RATE)
            # played in the background while we sleep, so Ctrl+C works
            winsound.PlaySound(wav, winsound.SND_FILENAME | winsound.SND_ASYNC)
            try:
                time.sleep(len(audio) / RATE + 0.3)
            finally:
                winsound.PlaySound(None, 0)     # stop, and let go of the file
    if failed:
        sys.exit(f"ERROR: {failed} of {len(voices)} voices failed")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nStopped.")
