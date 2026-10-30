#!/bin/sh
# bluejay: the two things bluebinder needs that the stock Pixel image does not
# provide, so Bluetooth has an hci0 at all.
#
# 1. /dev/vhci. bluebinder proxies the Android HAL into the kernel through the
#    virtual HCI driver, but Android never uses vhci, so the vendor does not ship
#    hci_vhci.ko and the module is not in vendor_dlkm. Ours is built from the same
#    kernel tree as the boot image (CONFIG_BT_HCIVHCI=m) and loads against the
#    stock bluetooth.ko, which the Android container's init has to have loaded
#    first - hence the wait below. There is no /lib/modules/<release> tree, so
#    modprobe cannot find it; insmod by absolute path.
#
# 2. connman must not hold Bluetooth blocked. The controller's rfkill
#    (nitrous_bluetooth) is not a host-side switch here, it is the HAL's own chip
#    power: the vendor HAL toggles it itself while bringing the controller up.
#    connman, with [Bluetooth] Enable=false (its default, because
#    DefaultEnabledTechnologies lists only ethernet and wifi), blocks that rfkill
#    again every time it sees it unblocked, cutting power under the HAL mid
#    initialisation: bluebinder then logs "ERROR: init reply: (nil), 2"
#    (GBINDER_STATUS_DEAD_OBJECT) and the HAL dies in close() with
#    "bad_function_call". Enabling the technology stops that fight.
#
# Idempotent, safe every boot.

# This ships in the generic halium-arm64 rootfs, so identify the device from the
# device tree, as bluejay-trusty-storage-fixup does. Anything else is left alone.
if ! tr '\0' '\n' < /proc/device-tree/compatible 2>/dev/null | grep -qi 'BLUEJAY'; then
    exit 0
fi

MODULE=/usr/lib/modules/hci_vhci.ko

if [ ! -d /sys/module/hci_vhci ]; then
    # hci_vhci depends on bluetooth.ko, loaded by the container's init.
    i=0
    while [ ! -d /sys/module/bluetooth ] && [ $i -lt 60 ]; do
        sleep 1
        i=$((i + 1))
    done
    if [ -d /sys/module/bluetooth ]; then
        insmod "$MODULE" || echo "bluejay-bluetooth-fixup: insmod $MODULE failed"
    else
        echo "bluejay-bluetooth-fixup: bluetooth.ko never appeared, not loading hci_vhci"
    fi
fi

# connman may still be coming up; enabling an already enabled technology is a no-op.
i=0
while [ $i -lt 30 ]; do
    if connmanctl enable bluetooth 2>&1 | grep -qiE 'enabled'; then
        break
    fi
    sleep 1
    i=$((i + 1))
done

exit 0
