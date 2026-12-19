#!/bin/sh

sock="/tmp/dwm.sock"

if [ ! -S "$sock" ]; then
	echo "Socket $sock not found"
	exit 1
fi

if [ "$#" -lt 2 ]; then
	echo "Use: $0 <action> \"<arguments>\""
	exit 1
fi

printf '%s\n' "$*" | timeout -k 1 1 nc -U "$sock"
