#!/usr/bin/env python3
# Runs one mutant in its own directory under argv[1]: vibe_tests writes fixed
# paths in TMPDIR and the working directory, and Mull runs mutants in parallel.
# Not a shell script: Mull enables a mutant through an environment variable whose
# name is not a valid shell identifier, and dash and bash drop those.
import os
import sys
import tempfile

scratch = tempfile.mkdtemp(prefix="mutant.", dir=sys.argv[1])
os.chdir(scratch)
os.environ["TMPDIR"] = scratch
os.execv(sys.argv[2], sys.argv[2:])
