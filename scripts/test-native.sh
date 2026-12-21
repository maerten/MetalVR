#!/bin/sh
# Runs the smoke test natively: metalvrd with the simulated headset, and the Metal test client against the
# macOS runtime. Leaves the encoded stream, one composed frame and the logs in build/out/.
#
#   scripts/test-native.sh [xr_smoke arguments...]
#   scripts/test-native.sh --test-frame-handoff --no-quad
#
# METALVR_DAEMON_ARGS adds arguments to metalvrd, e.g. "--eye 2144x2336 --codec hevc".
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
build=${METALVR_BUILD:-$root/build/native}
out=$root/build/out
name=${METALVR_TEST_NAME:-native}
port=${METALVR_PORT:-37950}
expected_drops=0
snapshot_frame=60
case " $* " in
*" --test-frame-handoff "*) expected_drops=1; snapshot_frame=1 ;;
esac
mkdir -p "$out"
rm -f "$out/$name.h264" "$out/$name.png" "$out/$name.daemon.log" "$out/$name.client.log"

# waits until the server listens (a cold machine takes more than a second to start it), or has exited
wait_listening() { # daemon log, daemon pid
  i=0
  while [ "$i" -lt 300 ] && ! grep -q "listening on" "$1" 2>/dev/null && kill -0 "$2" 2>/dev/null; do
    sleep 0.1
    i=$((i + 1))
  done
}

"$build/daemon/metalvrd" --driver sim --port "$port" --verbose \
  --dump "$out/$name.h264" --snapshot "$out/$name.png" --snapshot-frame "$snapshot_frame" --exit-after-session ${METALVR_DAEMON_ARGS:-} \
  >"$out/$name.daemon.log" 2>&1 &
daemon=$!
trap 'kill "$daemon" 2>/dev/null || true' EXIT
wait_listening "$out/$name.daemon.log" "$daemon"

status=0
METALVR_PORT=$port METALVR_LOG=1 "$build/tests/xr_smoke" \
  --runtime "$build/runtime/libmetalvr_openxr.dylib" "$@" >"$out/$name.client.log" 2>&1 || status=$?

# The server leaves by itself once the session's client is gone, after the encoder has put out its last frames;
# the stream is only complete when it has exited.
waited=0
while kill -0 "$daemon" 2>/dev/null && [ "$waited" -lt 100 ]; do
  sleep 0.1
  waited=$((waited + 1))
done
trap - EXIT
kill "$daemon" 2>/dev/null || true
wait "$daemon" 2>/dev/null || true

echo "--- client"
cat "$out/$name.client.log"
echo "--- server"
cat "$out/$name.daemon.log"

# The client passing only says the runtime accepted the frames. The stream the headset would get has to hold
# every completed frame, and decode.
echo "--- stream"
case " ${METALVR_DAEMON_ARGS:-} " in
*" hevc "*) codec=--hevc ;;
*) codec= ;;
esac
rendered=$(sed -n 's/^PASSED: \([0-9]*\) frames rendered.*/\1/p' "$out/$name.client.log")
if check=$("$build/tests/stream_check" "$out/$name.h264" $codec 2>&1); then
  echo "$check"
  decoded=$(printf '%s\n' "$check" | sed -n 's/.* \([0-9]*\) decoded.*/\1/p')
  if [ -n "$rendered" ] && [ "$decoded" != "$((rendered - expected_drops))" ]; then
    echo "FAILED: rendered $rendered, expected $expected_drops dropped, decoded $decoded"
    [ "$status" -ne 0 ] || status=1
  fi
else
  echo "$check"
  echo "FAILED: the encoded stream does not decode"
  [ "$status" -ne 0 ] || status=1
fi

# and the composed frame has to be the picture the client drew
echo "--- frame"
pattern=none
case " $* " in
*" --no-quad "*)
  case " $* " in
  *" --samples "* | *" --format "*) ;;
  *" --flip "*) pattern=bottom ;;
  *) pattern=top ;;
  esac
  ;;
esac
"$build/tests/frame_check" "$out/$name.png" --pattern "$pattern" || { [ "$status" -ne 0 ] || status=1; }
exit "$status"
