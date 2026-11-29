#!/bin/sh
# Screen Time: how long each game was played, per day and per hour (data from fr-playtime).
# Launched through appd like the other Tools, so EmulationStation is closed while it runs.
exec doas /usr/local/bin/appctl launch-application "sh -c '/usr/bin/screentime >> /home/player/.config/fakers36s/screentime.log 2>&1'"
