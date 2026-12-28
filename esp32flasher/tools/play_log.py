#!/usr/bin/env python3
"""A pretend board for the monitor screenshot: prints a log on a pseudo terminal. Usage: play_log.py <link> <log>"""
import os, pty, sys, time, tty
main, sub = pty.openpty()
tty.setraw(sub)
os.symlink(os.ttyname(sub), sys.argv[1])
for line in open(sys.argv[2], "rb"):
    time.sleep(0.15)
    os.write(main, line.rstrip(b"\n") + b"\r\n")
time.sleep(30)
