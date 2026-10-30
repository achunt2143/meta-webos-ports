SUMMARY = "Open wlan0 before ConnMan so it sees the real MAC, not the driver's placeholder"
DESCRIPTION = "A Broadcom DHD driver registers wlan0 at module load with a random \
00:90:4c:xx:xx:xx placeholder MAC, different on every boot, and only programs the real \
address when the interface is first opened. ConnMan builds every Wi-Fi service ID from the \
MAC it sees when it starts (wifi_<mac>_<ssid>_<security>), so the saved network from the \
previous boot never matches and the phone forgets its Wi-Fi password at every reboot. \
This service opens the interface first and waits for the real MAC, ordered before \
wpa-supplicant and connman. It does nothing unless wlan0 carries the Broadcom placeholder \
prefix, so other drivers are untouched."
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

SRC_URI = " \
    file://wlan-early-up \
    file://wlan-early-up.service \
"

S = "${UNPACKDIR}"

inherit systemd

PR = "r1"

RDEPENDS:${PN} = "iproute2"

# Deliberately generic over Halium machines, and self-gating at runtime on the
# placeholder MAC prefix. Not MACHINE-scoped: bluejay's rootfs is the generic
# halium-arm64 one, so a bluejay-scoped recipe would never reach the device.
COMPATIBLE_MACHINE = "(tissot|halium)"

do_install() {
    install -d ${D}${sbindir} ${D}${systemd_system_unitdir}
    install -m 0755 ${UNPACKDIR}/wlan-early-up ${D}${sbindir}/wlan-early-up
    install -m 0644 ${UNPACKDIR}/wlan-early-up.service ${D}${systemd_system_unitdir}/
}

SYSTEMD_SERVICE:${PN} = "wlan-early-up.service"
SYSTEMD_AUTO_ENABLE = "enable"
FILES:${PN} += "${systemd_system_unitdir}/wlan-early-up.service"
