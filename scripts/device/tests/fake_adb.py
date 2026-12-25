"""A fake adb for the tests: logs its arguments and answers from a scenario file.

The scenario (FAKE_ADB_SCENARIO, JSON) is a list of rules {"args": [...], "stdout": "", "stderr": "", "rc": 0}.
The first rule whose args equal the call answers it; a rule with "times" answers that many calls only. A call
no rule matches fails with exit code 99. Every call is appended to FAKE_ADB_LOG as one JSON line.
A rule may also carry "stdout_b64" (binary output, base64) and "stdin_to" (a file the call's stdin is saved to).
"""

import base64
import json
import os
import sys


def main() -> int:
    args = sys.argv[1:]
    with open(os.environ["FAKE_ADB_LOG"], "a", encoding="utf-8") as log:
        log.write(json.dumps(args) + "\n")
    path = os.environ["FAKE_ADB_SCENARIO"]
    with open(path, encoding="utf-8") as handle:
        rules = json.load(handle)
    for rule in rules:
        if rule["args"] == args and rule.get("times", 1) > 0:
            if "times" in rule:
                rule["times"] -= 1
                with open(path, "w", encoding="utf-8") as handle:
                    json.dump(rules, handle)
            if "stdin_to" in rule:
                with open(rule["stdin_to"], "wb") as saved:
                    saved.write(sys.stdin.buffer.read())
            sys.stdout.write(rule.get("stdout", ""))
            sys.stdout.flush()
            sys.stdout.buffer.write(base64.b64decode(rule.get("stdout_b64", "")))
            sys.stderr.write(rule.get("stderr", ""))
            return rule.get("rc", 0)
    sys.stderr.write(f"fake adb: unexpected call {args}\n")
    return 99


if __name__ == "__main__":
    sys.exit(main())
