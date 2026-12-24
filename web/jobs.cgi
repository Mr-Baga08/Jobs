#!/bin/sh
# The web server starts this for each request.
exec "$(dirname "$0")/../bin/jobs" web
