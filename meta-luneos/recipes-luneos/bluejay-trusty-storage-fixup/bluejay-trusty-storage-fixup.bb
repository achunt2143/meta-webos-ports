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

SUMMARY = "bluejay: keep Trusty secure storage intact in the Android container"
DESCRIPTION = "Two fixes for Trusty's secure storage. A pre-start hook stops \
the container's init from restarting storageproxyd while Trusty is using it, \
which panics the kernel and can cost the phone its fingerprint calibration. A \
service moves a stale data-tier file aside once per userdata. Neither touches \
the persist tier (/mnt/vendor/persist/ss/0)."
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

# Scoped to sargo, bluejay's build stand-in on this branch, since it has no
# MACHINE of its own here. The scripts check the device tree before doing
# anything, so a real sargo is left alone.
COMPATIBLE_MACHINE = "^sargo$"

S = "${UNPACKDIR}"

inherit webos_systemd
WEBOS_SYSTEMD_SERVICE = "bluejay-trusty-storage-fixup.service"
WEBOS_SYSTEMD_SCRIPT = "bluejay-trusty-storage-fixup.sh"

# Run just before the container starts, see bluejay-trusty-storage.conf.
SRC_URI += "file://56-bluejay-trusty-storage file://bluejay-trusty-storage.conf"
LXC_PRESTART_DIR = "${localstatedir}/lib/lxc/android/pre-start.d"

do_install:append() {
    install -d ${D}${LXC_PRESTART_DIR}
    install -m 0755 ${UNPACKDIR}/56-bluejay-trusty-storage ${D}${LXC_PRESTART_DIR}/
    install -d ${D}${systemd_system_unitdir}/android-system.service.d
    install -m 0644 ${UNPACKDIR}/bluejay-trusty-storage.conf ${D}${systemd_system_unitdir}/android-system.service.d/
}

FILES:${PN} += "${LXC_PRESTART_DIR}/56-bluejay-trusty-storage"
