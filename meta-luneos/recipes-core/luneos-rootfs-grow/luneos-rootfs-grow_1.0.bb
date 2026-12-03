SUMMARY = "Grow the loop-mounted rootfs.img of a Halium-style LuneOS install when it is nearly full"
DESCRIPTION = "The rootfs is a file on userdata mounted as /, built only slightly larger than its content. \
This oneshot extends the file and grows the ext4 online when / has little free space left and userdata has room."
SECTION = "webos/base"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
PV = "1.0"

inherit allarch systemd

SRC_URI = "file://luneos-rootfs-grow file://luneos-rootfs-grow.service"
# Everything in SRC_URI is a local file.
S = "${UNPACKDIR}"

SYSTEMD_SERVICE:${PN} = "luneos-rootfs-grow.service"
SYSTEMD_AUTO_ENABLE = "enable"

do_install() {
    install -d ${D}${sbindir} ${D}${systemd_system_unitdir}
    install -m 0755 ${UNPACKDIR}/luneos-rootfs-grow ${D}${sbindir}/luneos-rootfs-grow
    install -m 0644 ${UNPACKDIR}/luneos-rootfs-grow.service ${D}${systemd_system_unitdir}/luneos-rootfs-grow.service
}

# The script gates itself (a loop-mounted / backed by /userdata/rootfs.img), so it is safe on every machine.
RDEPENDS:${PN} = "e2fsprogs-resize2fs util-linux-losetup util-linux-fallocate"
