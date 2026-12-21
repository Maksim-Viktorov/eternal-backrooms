#!/bin/bash
# Records the game's window and the computer's sound to an mp4 with ffmpeg.
#
# Usage:   tools/record_video.sh [seconds] [output.mp4] [options for backrooms ...]
# Default: tools/record_video.sh 10 recording.mp4    (a 10 s test, saved in the folder you run it from)
# Example: tools/record_video.sh 280 take1.mp4 --pose corridor --flashlight
#
# It starts the game (build/backrooms), records its window at 30 frames a second, and the sound from the monitor of
# your default output: everything the computer plays, so close other programs that make sound first. The recording
# stops after the given seconds, or earlier when you press Esc in the game; then the game is closed.
# It records the game's window itself, not an area of the screen: on a desktop that composites its windows, as GNOME
# does, a window that covers the game is not recorded. Do not resize the game's window while recording.

HERE="$(cd "$(dirname "$0")/.." && pwd)"
DURATION="${1:-10}"
OUTPUT="$(realpath -m "${2:-recording.mp4}")"
shift $(( $# < 2 ? $# : 2 ))    # the rest are the game's options

command -v ffmpeg > /dev/null || { echo "ffmpeg not found. Install it with:  sudo apt install ffmpeg"; exit 1; }
command -v xwininfo > /dev/null || { echo "xwininfo not found. Install it with:  sudo apt install x11-utils"; exit 1; }
[ -x "$HERE/build/backrooms" ] || { echo "build/backrooms not found. Build it first (see README.md)."; exit 1; }

"$HERE/build/backrooms" "$@" &
APP=$!

# Find the window of the game just started: its class stays "Eternal Backrooms" while the title shows the frame rate,
# and its process ID is ours. Wait up to 10 s, then give the window manager a moment to place it.
WID=""
for i in $(seq 50); do
	for id in $(xwininfo -root -tree | awk '/\("Eternal Backrooms" "Eternal Backrooms"\)/ {print $1}'); do
		if xprop -id "$id" _NET_WM_PID 2> /dev/null | grep -qw "$APP"; then WID=$id; fi
	done
	[ -n "$WID" ] && break
	sleep 0.2
done
[ -n "$WID" ] || { echo "Could not find the game's window."; kill $APP; exit 1; }
sleep 1

# The window itself (-window_id), not an area of the screen; its size cropped to even numbers, which H.264 needs.
# The sound: the monitor of the default output (PulseAudio, or PipeWire's PulseAudio service).
ffmpeg -nostdin -loglevel error -y \
	-thread_queue_size 1024 -f x11grab -window_id "$WID" -draw_mouse 0 -framerate 30 -i "$DISPLAY" \
	-thread_queue_size 1024 -f pulse -i @DEFAULT_MONITOR@ \
	-t "$DURATION" -vf "crop=trunc(iw/2)*2:trunc(ih/2)*2" \
	-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuv420p -c:a aac -b:a 192k "$OUTPUT" &
FF=$!
echo "Recording the game's window and sound for $DURATION s (Esc in the game stops it earlier)."

# Whichever ends first: the recording (then close the game), or the game (then stop ffmpeg, so that it finishes the
# file properly; SIGTERM, not Ctrl+C, as a script's background jobs ignore SIGINT)
while kill -0 $APP 2> /dev/null && kill -0 $FF 2> /dev/null; do sleep 0.2; done
kill -TERM $FF 2> /dev/null
wait $FF
kill -TERM $APP 2> /dev/null
wait $APP 2> /dev/null

# How loud the sound in the file is: a mean far below -60 dB means no sound was recorded
VOLUME=$(ffmpeg -nostdin -hide_banner -i "$OUTPUT" -af volumedetect -vn -f null - 2>&1 | awk '/mean_volume/ {print $5}')
echo "Saved $OUTPUT ($(ffprobe -v error -show_entries format=duration -of csv=p=0 "$OUTPUT") s, sound at a mean of ${VOLUME:-?} dB)"
