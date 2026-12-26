"""An accent colour out of a settings file: numbers for a shader, half as bright, written back."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from colors import from_bytes, from_text, to_bytes, to_text  # noqa: E402

for written in ("#ff8800", "#4af", "#20406080"):
    r, g, b, a = from_bytes(from_text(written))
    dark = to_text(to_bytes((r / 2, g / 2, b / 2, a)))
    print(f"{written:9}  for the shader {r:.3f} {g:.3f} {b:.3f} {a:.3f}  half as bright {dark}")
