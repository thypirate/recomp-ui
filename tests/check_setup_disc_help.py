#!/usr/bin/env python3
"""The host's own text under "Disc image" (RecompLauncherCGameInfo.setup_disc_help).

The default text names every format the framework reads. A host that reads
fewer gives its own text, so that the window offers no format it then refuses.
Checked: the model takes the text over and clears it with the other setup
fields, and the one-disc PlayStation step draws it in place of the default.

Usage: check_setup_disc_help.py <recomp-ui root>
"""
import re
import sys
from pathlib import Path

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
header = (root / "src" / "recomp_launcher.h").read_text(encoding="utf-8")
model = (root / "src" / "common" / "launcher_model.c").read_text(encoding="utf-8")
view = (root / "src" / "common" / "backends" / "imgui" / "launcher_imgui.cpp").read_text(encoding="utf-8")
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


check("const char* setup_disc_help;" in header and "#define RECOMP_LAUNCHER_HAS_SETUP_DISC_HELP 1" in header,
      "the field and the macro that announces it must both be in recomp_launcher.h")
check(re.search(r"m->setup_disc_help\s*= game->setup_disc_help;", model) is not None, "the model must take the text over")
check("m->setup_disc_help = NULL;" in model, "a host without the setup window must not leave a text behind")
check(re.search(r'if \(m->setup_disc_help && m->setup_disc_help\[0\]\)\s*'
                r'ImGui::TextColored\(col\(th\.text_muted\), "%s", m->setup_disc_help\);\s*'
                r'else\s+ImGui::TextColored\(col\(th\.text_muted\),\s*'
                r'"NOTE: psxrecomp games require', view) is not None,
      "the step must draw the host's text, or else the default one")

for what in failures:
    print(f"FAIL: {what}", file=sys.stderr)
print("FAILED" if failures else "all passed")
sys.exit(1 if failures else 0)
