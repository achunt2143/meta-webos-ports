#!/bin/sh
# bluejay: Trusty's secure storage app hits an internal consistency
# assertion trying to use two specific backing files -
#     Assert fail: !block_cache_entry_data_is_dirty(entry)
#         (block_cache.c: block_get_cleared_super: 1536)
# - which Trusty treats as fatal to the whole secure OS ("panic (caller
# 0x***): Unclean exit from critical app", "HALT: (reason = 9)"), taking
# the kernel down with it (SMC_SC_NOP failed -11, "Kernel panic - not
# syncing: trusty crashed"). See bluejay-audio-blocker-SOLVED and
# bluejay-trusty-storage-panic-root-cause in project memory for the full
# trace - this was the actual audio blocker, not tipc/virtio ordering.
#
# Both files predate this LuneOS boot (this device's bootloader reports
# verifiedbootstate=orange/unlocked, and Trusty's own filesystem checks do
# not tolerate data sealed under a different boot state) and/or carry
# partial writes from any earlier crashed boot attempt. Once Trusty
# actually crashes trying to use them there is nothing left they are good
# for - moving them aside lets Trusty format fresh storage instead.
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

# The persist tier is listed for completeness, but it normally is not mounted at
# its final path this early (mnt-vendor-persist.mount becomes active a couple of
# seconds after this runs), so in practice only the data tier is touched here.
for f in /android/data/vendor/ss/0 /mnt/vendor/persist/ss/0; do
    if [ -f "$f" ]; then
        # Time-stamped so a second clear cannot overwrite the first one's
        # leftovers, which are the only copy of those bytes.
        mv "$f" "$f.stale-pre-luneos.$(date +%s)"
        echo "bluejay-trusty-storage-fixup: moved aside $f" > /dev/kmsg
    fi
done

: > "$STAMP"
echo "bluejay-trusty-storage-fixup: done, will not clear again until the stamp is removed" > /dev/kmsg

exit 0
