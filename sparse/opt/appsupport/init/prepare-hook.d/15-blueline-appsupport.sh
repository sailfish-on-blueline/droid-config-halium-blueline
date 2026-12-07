#!/bin/sh
# Pixel 3 (blueline) Halium 12 AppSupport compatibility hook

chmod 0666 /dev/kgsl-3d0 /dev/ion 2>/dev/null || :

VNDK31_LIB64="/android/apex/com.android.vndk.v31/lib64"
TARGET_LIB64="/opt/appsupport/vendor/lib64"
if [ -d "$VNDK31_LIB64" ]; then
    mkdir -p "$TARGET_LIB64"
    for f in "$VNDK31_LIB64"/android.hardware.graphics.*.so; do
        [ -f "$f" ] || continue
        base="$(basename "$f")"
        [ -e "$TARGET_LIB64/$base" ] || cp -a "$f" "$TARGET_LIB64/$base"
    done
fi

if [ -n "${ANDROID_DATA:-}" ] && command -v python3 >/dev/null 2>&1; then
    python3 - "$ANDROID_DATA" 2>/dev/null <<'PYTHON' || :
import os
import sys

for sub in ('user', 'user_de'):
    p = os.path.join(sys.argv[1], sub)
    if os.path.exists(p):
        try:
            os.getxattr(p, 'security.selinux')
        except OSError:
            os.setxattr(p, 'security.selinux', b'u:object_r:system_data_file:s0\x00')
PYTHON
fi
