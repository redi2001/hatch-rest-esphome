"""Updates a Hatch looks for and installs by itself, and only when this firmware's publisher signed them.

The update entity here (update: platform: hatch_update) is the one the page, Home Assistant and the Hatch itself
ask. It reads the manifest at the Hatch's update address, checks the statement signed in it against the public key
built into the firmware before it believes anything in the file, shows what that statement offers, and installs
only that, checking the image's size and SHA-256 before the Hatch is told to start from it. See updater.h (what is
decided), signed_manifest.h (the proof), hatch_update.cpp (the task that does it) and update.py.
"""
CODEOWNERS = []
