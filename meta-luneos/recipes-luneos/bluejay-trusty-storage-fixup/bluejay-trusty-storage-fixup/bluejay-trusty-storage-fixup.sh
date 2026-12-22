#!/bin/sh
# bluejay: move a stale Trusty data-tier file aside, once per userdata.
#
# /data/vendor/ss/0 is Trusty's "td" storage. It is tied to a root recorded in
# RPMB, so a file left over from another install no longer matches. Moving it
# aside lets Trusty format a fresh one.
#
# NEVER touch /mnt/vendor/persist/ss/0 here, whatever state it is in. That is the
# "tdp" tier. It holds the fingerprint sensor's calibration, and unlike td this
# firmware does not recreate it: move it, or put an older copy back after Trusty
# has written to it, and the fingerprint reader stops working for good. This
# script used to list it, on the theory that both files were simply stale.
#
# The crash that theory came from,
#     Assert fail: !block_cache_entry_data_is_dirty(entry)
#         (block_cache.c: block_get_cleared_super: 1536)
# is caused by init restarting storageproxyd while Trusty is using it. The
# pre-start.d/56-bluejay-trusty-storage hook in this recipe removes that restart.
#
# Runs ONCE per userdata, guarded by a stamp file on the data partition.
#
# It used to run on every boot and move aside whatever "ss/0" existed. That
# is wrong once Trusty has formatted fresh storage: the file is then live
# secure storage, not a stale leftover, and moving it away on each boot
# throws away everything stored in it. The fingerprint trusted app keeps its
# enrolled templates (LHBM_finger_*.so) in exactly this tier, so enrolled
# fingers would have been erased by every reboot.
#
# The stamp lives on the data partition so it follows the data it describes:
# a freshly flashed userdata has no stamp (and no stale file), and restoring
# an old userdata that carries stale storage has no stamp either, so it is
# cleared again once. To force a re-clear after a Trusty storage panic, either
# delete the stamp or boot with "luneos.clear_trusty_storage" on the kernel
# command line.
#
# mv, not rm: moving aside is enough to get Trusty to treat the path as
# absent and format fresh, and keeps the original bytes on disk rather
# than discarding them irreversibly for no operational benefit.

# This ships in the generic halium-arm64 rootfs, which boots every arm64 Halium
# device, so it has to identify the device itself. It runs before the Android
# container, so getprop is not available yet and neither is luneos-device-config's
# /run/luneos-device - the device tree is, from the first moment of boot:
#     $ tr '\0' '\n' < /proc/device-tree/compatible
#     google,GS101 BLUEJAY
#     google,GS101
# Anything else leaves secure storage alone. Other Tensor devices reach the same
# Trusty code but have not been shown to need this, and moving another device's
# secure storage aside on a guess is not a safe default.
if ! tr '\0' '\n' < /proc/device-tree/compatible 2>/dev/null | grep -qi 'BLUEJAY'; then
    exit 0
fi

STAMP=/android/data/.luneos-trusty-storage-cleared

# The stamp is only meaningful on the real data partition. If it is not mounted
# yet, writing one would land in the rootfs directory underneath and be hidden
# by the mount, so refuse rather than clear storage that cannot be recorded.
if ! grep -q ' /android/data ' /proc/mounts; then
    echo "bluejay-trusty-storage-fixup: /android/data is not mounted, leaving secure storage alone" > /dev/kmsg
    exit 0
fi

if grep -q 'luneos.clear_trusty_storage' /proc/cmdline; then
    echo "bluejay-trusty-storage-fixup: luneos.clear_trusty_storage on the command line, clearing again" > /dev/kmsg
    rm -f "$STAMP"
fi

if [ -e "$STAMP" ]; then
    exit 0
fi

f=/android/data/vendor/ss/0
if [ -f "$f" ]; then
    # Time-stamped so a second clear cannot overwrite the first one's leftovers,
    # which are the only copy of those bytes.
    mv "$f" "$f.stale-pre-luneos.$(date +%s)"
    echo "bluejay-trusty-storage-fixup: moved aside $f" > /dev/kmsg
fi

: > "$STAMP"
echo "bluejay-trusty-storage-fixup: done, will not clear again until the stamp is removed" > /dev/kmsg

exit 0
