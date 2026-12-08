SUMMARY = "MFDS Lab/Development Kiosk Image (DO NOT DEPLOY TO PRODUCTION)"
DESCRIPTION = "Development variant of mfds-image enabling debug-tweaks, lab root credentials, and password SSH login for local bring-up only."

require mfds-image.bb

IMAGE_FEATURES += "debug-tweaks"

MFDS_DROPBEAR_EXTRA_ARGS = ""

# Lab/dev-only root password ("root")
EXTRA_USERS_PARAMS = " \
    usermod -p '\$6\$Qsq.a9thaNx7y.OT\$o7XTytBUzMh5B/rVZWtGGX/mr5dIMSVsvLV4oDusNCNl2YzI3Tk7McDRgb5ynk2x/vVrYPAVD8CIVlrw2QAya1' root; \
"
