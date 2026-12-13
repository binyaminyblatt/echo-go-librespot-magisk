#!/system/bin/sh
ui_print "- Setting permissions for go_librespot"
set_perm_recursive "$MODPATH/bin" 0 0 0755 0755
set_perm "$MODPATH/service.sh" 0 0 0755
mkdir -p /data/adb/go_librespot
chmod 750 /data/adb/go_librespot
if [ ! -p /data/adb/go_librespot/audio.fifo ]; then
    rm -f /data/adb/go_librespot/audio.fifo
    mkfifo -m 660 /data/adb/go_librespot/audio.fifo
fi
ui_print "- Done! Reboot or run $MODPATH/service.sh to start."
