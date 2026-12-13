#!/system/bin/sh
MODDIR="${0%/*}"
DATA_DIR="/data/adb/go_librespot"
FIFO_PATH="$DATA_DIR/audio.fifo"
CONF_PATH="$DATA_DIR/config.yml"
LOG_PATH="$DATA_DIR/daemon.log"

mkdir -p "$DATA_DIR"
chmod 750 "$DATA_DIR"

log() {
    echo "[$(date '+%Y-%m-%d %H:%M:%S')] $*" >> "$LOG_PATH"
    # Keep log under ~256KB
    if [ -f "$LOG_PATH" ] && [ "$(wc -c < "$LOG_PATH")" -gt 262144 ]; then
        tail -n 200 "$LOG_PATH" > "$LOG_PATH.tmp" && mv "$LOG_PATH.tmp" "$LOG_PATH"
    fi
}

# Wait until Android boot completes
while [ "$(getprop sys.boot_completed)" != "1" ]; do
    sleep 2
done
sleep 5

# Create FIFO if missing
if [ ! -p "$FIFO_PATH" ]; then
    rm -f "$FIFO_PATH"
    mkfifo -m 660 "$FIFO_PATH"
fi

# Determine default device name from /data/adb/echo_identity.conf if present
DEVICE_NAME=""
if [ -f /data/adb/echo_identity.conf ]; then
    # shellcheck disable=SC1091
    . /data/adb/echo_identity.conf
fi
if [ -z "$DEVICE_NAME" ]; then
    DEVICE_NAME="$(getprop ro.product.model)"
fi
if [ -z "$DEVICE_NAME" ]; then
    DEVICE_NAME="Echo Show 5"
fi

# Generate default config.yml on first boot only
if [ ! -f "$CONF_PATH" ]; then
    cat > "$CONF_PATH" <<EOF
device_name: "${DEVICE_NAME}"
device_type: speaker
audio_backend: pipe
audio_output_pipe: "${FIFO_PATH}"
audio_output_pipe_format: s16le
audio_output_pipe_wait_for_reader: false
bitrate: 160
initial_volume: 60
volume_steps: 25
zeroconf_enabled: true
zeroconf_port: 0
log_level: info
server:
  enabled: false
EOF
    log "Wrote default config.yml for device_name=${DEVICE_NAME}"
fi

# Avoid duplicate instances
if pgrep -f "$MODDIR/bin/aaudio_pipe" >/dev/null 2>&1; then
    killall aaudio_pipe 2>/dev/null || true
fi
if pgrep -f "$MODDIR/bin/go-librespot" >/dev/null 2>&1; then
    killall go-librespot 2>/dev/null || true
fi

# Supervise aaudio_pipe
(
    while [ ! -f "$MODDIR/disable" ] && [ ! -f "$MODDIR/remove" ]; do
        log "Starting aaudio_pipe"
        "$MODDIR/bin/aaudio_pipe" "$FIFO_PATH" >> "$LOG_PATH" 2>&1
        rc=$?
        log "aaudio_pipe exited (rc=$rc); restarting in 3s"
        sleep 3
    done
) &

sleep 1

# Supervise go-librespot
(
    while [ ! -f "$MODDIR/disable" ] && [ ! -f "$MODDIR/remove" ]; do
        log "Starting go-librespot"
        "$MODDIR/bin/go-librespot" --config_dir "$DATA_DIR" >> "$LOG_PATH" 2>&1
        rc=$?
        log "go-librespot exited (rc=$rc); restarting in 5s"
        sleep 5
    done
) &
