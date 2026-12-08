FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI:append:raspberrypi4-64 = " \
    file://disable-usb.cfg \
    file://redundant-env.cfg \
"
