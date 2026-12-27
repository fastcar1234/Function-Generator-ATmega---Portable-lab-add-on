"""Runs micropython/funcgen.py in the real MicroPython, connected to the real
firmware on the simulated board.  Started by tests/run_all.sh

    MicroPython  <--text lines-->  this program  <--text lines-->  fgsim
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "sim"))
from board import Board, POWER_ON, EXTERNAL          # noqa: E402

env = dict(os.environ, MICROPYPATH=os.pathsep.join(
    [os.path.join(HERE, "..", "..", "micropython"), HERE, ".frozen"]))
pico = subprocess.Popen(["micropython", os.path.join(HERE, "test_funcgen.py")], text=True, env=env,
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE)
board = None
finished = False
for line in pico.stdout:
    line = line.rstrip("\n")
    if not line.startswith("@"):
        print(line)
        finished = finished or line.startswith("all driver tests passed")
        continue
    if line.startswith("@new"):                      # switch the generator off and on
        if board:
            board.close()
        board = Board(cause=POWER_ON if "cold" in line else EXTERNAL)
        answer = "ok"
    else:
        answer = board.ask(line[1:])
    pico.stdin.write(answer + "\n")
    pico.stdin.flush()
pico.wait()
sys.exit(0 if finished and pico.returncode == 0 else 1)
