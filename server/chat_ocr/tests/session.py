# Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
"""Interactive Windows test on an Intel NPU. Pass the development build's server directory."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def main(folder: Path) -> int:
    folder = folder.resolve(strict=True)
    test = folder / "cxxime-chat-session.exe"
    server = folder / "zhiyi-server.exe"
    # The production server has no --test-user-data. Never run it in this test.
    cache = next((p / "CMakeCache.txt" for p in folder.parents if (p / "CMakeCache.txt").is_file()), None)
    if not (test.is_file() and server.is_file() and cache
            and "CXXIME_PRODUCTION_BUILD:BOOL=OFF" in cache.read_text(encoding="utf-8").splitlines()):
        raise SystemExit("Build the cxxime-chat-session target in a development build first")

    with tempfile.TemporaryDirectory(prefix="zhiyi-chat-session-") as root:
        # The two messages occupy (100,40)-(800,360) inside the 800x400 client.
        settings = {
            "privacy": {"chat_ocr": True, "chat_areas": [{"path": str(test), "class": "ZhiyiSyntheticChatOCR",
                                                         "rect": [1250, 1000, 10000, 9000]}],
                        "experience_program": True, "collect_input": True},
            "engine": {"candidate_learning": False},
            "laya": {"cache": False, "compose": False, "next_words": False},
            "profile": {"enabled": False},
        }
        (Path(root) / "default.json").write_text(json.dumps(settings), encoding="utf-8")
        process = subprocess.Popen([server, "--test-user-data", root], creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            # Allow the test pipe and both OCR networks to start, independently of the input deadline.
            time.sleep(3)
            if process.poll() is not None:
                raise SystemExit("Development server failed to start or the test pipe is busy")
            result = subprocess.run([test, str(process.pid)], timeout=60, capture_output=True)
            print(result.stdout.decode("utf-8", "replace").replace("\r", ""), end="")
            print(result.stderr.decode("utf-8", "replace").replace("\r", ""), end="", file=sys.stderr)
            if result.returncode:
                raise SystemExit(f"Chat session test failed ({result.returncode})")
            process.wait(timeout=10)
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)

        records = [json.loads(line) for path in Path(root).rglob("input-*.jsonl")
                   for line in path.read_text(encoding="utf-8-sig").splitlines() if line]
        if not any(record.get("code") == "youjian" and record.get("committed") == "右键"
                   and record.get("laya_context") == "" for record in records):
            raise SystemExit("Expected a real commit in the isolated input log, with an empty caret context")
        for path in Path(root).rglob("*"):
            if path.is_file():
                data = path.read_bytes()
                for message in ("菜单怎么打开", "用鼠标点", "点右键试试", "小林同学", "区域外文字"):
                    if any(message.encode(enc) in data for enc in ("utf-8", "utf-16-le")):
                        raise SystemExit(f"Unexpected fixture text in {path.name}")
        print("Passed. Commit logged with empty context. No recognized messages in the isolated user data.")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python server/chat_ocr/tests/session.py build/server[/Release]")
    raise SystemExit(main(Path(sys.argv[1])))
