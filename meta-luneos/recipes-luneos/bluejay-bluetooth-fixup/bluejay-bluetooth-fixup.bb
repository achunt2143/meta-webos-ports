# @@@LICENSE
#
#      Copyright (c) 2026 LuneOS Team
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# LICENSE@@@

SUMMARY = "bluejay: hci_vhci module and connman setting that bluebinder needs"
DESCRIPTION = "bluebinder proxies the Android Bluetooth HAL into the kernel \
through /dev/vhci. The Pixel's vendor image does not ship hci_vhci.ko, and \
connman blocks the controller's rfkill (which is the HAL's own chip power), \
killing the HAL during initialisation. Loads the module and enables Bluetooth \
in connman before bluebinder.service starts. See the comments in \
bluejay-bluetooth-fixup.sh."
LICENSE = "Apache-2.0 & GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10 \
                    file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

# Deliberately no COMPATIBLE_MACHINE: bluejay's rootfs is the generic
# halium-arm64 one, so a machine-scoped recipe would never reach the device. The
# script identifies the device from /proc/device-tree/compatible at runtime, as
# bluejay-trusty-storage-fixup does.

# hci_vhci.ko is prebuilt: there is no kernel in this build to compile it
# against. It is drivers/bluetooth/hci_vhci.c from the kernel tree behind the
# boot image (luneos-bootimg-bluejay, CONFIG_BT_HCIVHCI=m), built in the same
# Kleaf run as the kernel it has to load into:
#     vermagic=6.1.172-android14-11-maybe-dirty SMP preempt mod_unload modversions aarch64
# modversions means it only loads into a kernel with matching symbol CRCs. If
# the boot image's kernel is rebuilt, rebuild this module from the same tree and
# replace the file, or insmod fails (logged by the script, and Bluetooth is lost,
# nothing else).
SRC_URI += "file://hci_vhci.ko"

S = "${UNPACKDIR}"

inherit webos_systemd
WEBOS_SYSTEMD_SERVICE = "bluejay-bluetooth-fixup.service"
WEBOS_SYSTEMD_SCRIPT = "bluejay-bluetooth-fixup.sh"

do_install:append() {
    install -d ${D}${nonarch_libdir}/modules
    install -m 0644 ${UNPACKDIR}/hci_vhci.ko ${D}${nonarch_libdir}/modules/hci_vhci.ko
}

FILES:${PN} += "${nonarch_libdir}/modules/hci_vhci.ko"

# A prebuilt kernel module: stripped and not linked by this build's toolchain.
INSANE_SKIP:${PN} += "already-stripped ldflags arch buildpaths"
