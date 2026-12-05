"""A scissored pass must not bind its render target again: SetRenderTarget resets the scissor rect to the whole
target. Pipeline::copyScene did (through runPass): the copy of the TMUF map editor's second camera (a 480 x 258
corner) covered the whole screen with black (my trace_0 and screen 418 of 2026-12-06).

Scans the given C++ files: after a SetScissorRect, until the scissor test goes off or the function ends, a
runPass( or SetRenderTarget( is an error. Exit code 0 = none found.
"""
import re
import sys

FUNCTION_START = re.compile(r"^[A-Za-z].*\)\s*(const\s*)?\{\s*$")


def check(path):
    errors = []
    scissored = 0  # line of the SetScissorRect in force, 0 none
    with open(path, encoding="utf-8", errors="replace") as f:
        for number, line in enumerate(f, 1):
            code = line.split("//", 1)[0]
            if FUNCTION_START.match(line):
                scissored = 0
            if "SCISSORTESTENABLE, FALSE" in code:
                scissored = 0
            if scissored and ("runPass(" in code or "SetRenderTarget(" in code):
                errors.append(f"{path}:{number}: binds a render target after the scissor rect of line {scissored}: "
                              "the rect resets to the whole target")
            if "SetScissorRect(" in code:
                scissored = number
    return errors


def main(paths):
    errors = []
    for path in paths:
        errors += check(path)
    for e in errors:
        print(e)
    if errors:
        print(f"check_scissor_order: {len(errors)} scissored pass(es) that bind their target again")
        return 1
    print(f"check_scissor_order: {len(paths)} file(s), every scissored pass keeps its rect")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
