#!/usr/bin/env bash
set -euo pipefail

APP_DIR="$HOME/Applications/DYMO Label Studio.app"
TMP_DIR="$(mktemp -d /tmp/dymo-app-build.XXXXXX)"
trap 'rm -rf "$TMP_DIR"' EXIT

mkdir -p "$TMP_DIR/DYMO Label Studio.app/Contents/MacOS" \
         "$TMP_DIR/DYMO Label Studio.app/Contents/Resources" \
         "$TMP_DIR/iconset"

# 1. Compile native macOS Mach-O launcher (arm64 on Apple Silicon — zero Rosetta!)
cat <<'EOF' > "$TMP_DIR/app_launch.c"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int is_server_up(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;

    struct timeval tv = {0, 250000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8750);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int ok = (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    close(fd);
    return ok;
}

static void run_cmd(char *const argv[]) {
    pid_t pid = fork();
    if (pid == 0) {
        execv(argv[0], argv);
        _exit(127);
    } else if (pid > 0) {
        int status = 0;
        waitpid(pid, &status, 0);
    }
}

int main(void) {
    if (!is_server_up()) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char plist[1024];
            snprintf(plist, sizeof(plist), "%s/Library/LaunchAgents/com.dymo-studio.server.plist", home);
            if (access(plist, R_OK) == 0) {
                char target[128];
                char domain[64];
                uid_t uid = getuid();
                snprintf(target, sizeof(target), "gui/%u/com.dymo-studio.server", uid);
                snprintf(domain, sizeof(domain), "gui/%u", uid);

                char *kick_argv[] = {"/bin/launchctl", "kickstart", "-k", target, NULL};
                run_cmd(kick_argv);

                if (!is_server_up()) {
                    char *boot_argv[] = {"/bin/launchctl", "bootstrap", domain, plist, NULL};
                    run_cmd(boot_argv);
                }

                for (int i = 0; i < 20; i++) {
                    if (is_server_up()) break;
                    usleep(200000);
                }
            }
        }
    }

    char *open_argv[] = {"/usr/bin/open", "http://127.0.0.1:8750", NULL};
    run_cmd(open_argv);
    return 0;
}
EOF

clang -O2 -Wall -Wextra -o "$TMP_DIR/DYMO Label Studio.app/Contents/MacOS/launch" "$TMP_DIR/app_launch.c"
chmod 755 "$TMP_DIR/DYMO Label Studio.app/Contents/MacOS/launch"

# 2. Generate 1024x1024 studio app icon using built-in CoreGraphics + ImageIO
cat <<'EOF' > "$TMP_DIR/make_icon.c"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <stdio.h>
#include <stdlib.h>

static CGPathRef create_rounded_rect(CGRect r, CGFloat rad) {
    return CGPathCreateWithRoundedRect(r, rad, rad, NULL);
}

static CGColorRef rgba(CGColorSpaceRef cs, CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
    CGFloat comps[4] = {r, g, b, a};
    return CGColorCreate(cs, comps);
}

static void draw_tile_bars(CGContextRef ctx, CGColorSpaceRef cs, CGRect cell, int accent, int hasBadge) {
    CGColorRef dark = accent ? rgba(cs, 0.04, 0.44, 0.92, 1.0) : rgba(cs, 0.11, 0.11, 0.13, 1.0);
    CGColorRef sub  = accent ? rgba(cs, 0.04, 0.44, 0.92, 0.52) : rgba(cs, 0.25, 0.26, 0.30, 0.52);
    CGFloat cx = CGRectGetMidX(cell);
    CGFloat cy = CGRectGetMidY(cell);

    if (hasBadge) {
        CGRect chip = CGRectMake(CGRectGetMinX(cell) + 26, cy - 22, 44, 44);
        CGPathRef p = create_rounded_rect(chip, 10);
        CGContextSetFillColorWithColor(ctx, dark);
        CGContextAddPath(ctx, p);
        CGContextFillPath(ctx);
        CGPathRelease(p);

        CGRect bar1 = CGRectMake(CGRectGetMaxX(chip) + 18, cy + 6, cell.size.width - 118, 22);
        p = create_rounded_rect(bar1, 10);
        CGContextAddPath(ctx, p);
        CGContextFillPath(ctx);
        CGPathRelease(p);

        CGRect bar2 = CGRectMake(CGRectGetMaxX(chip) + 18, cy - 22, (cell.size.width - 118) * 0.72, 14);
        p = create_rounded_rect(bar2, 7);
        CGContextSetFillColorWithColor(ctx, sub);
        CGContextAddPath(ctx, p);
        CGContextFillPath(ctx);
        CGPathRelease(p);
    } else {
        CGFloat w1 = cell.size.width * 0.62;
        CGFloat w2 = cell.size.width * 0.44;
        CGRect bar1 = CGRectMake(cx - w1 / 2.0, cy + 8, w1, 24);
        CGPathRef p = create_rounded_rect(bar1, 11);
        CGContextSetFillColorWithColor(ctx, dark);
        CGContextAddPath(ctx, p);
        CGContextFillPath(ctx);
        CGPathRelease(p);

        CGRect bar2 = CGRectMake(cx - w2 / 2.0, cy - 24, w2, 15);
        p = create_rounded_rect(bar2, 7);
        CGContextSetFillColorWithColor(ctx, sub);
        CGContextAddPath(ctx, p);
        CGContextFillPath(ctx);
        CGPathRelease(p);
    }
    CGColorRelease(dark);
    CGColorRelease(sub);
}

int main(int argc, char **argv) {
    const char *outPath = (argc > 1) ? argv[1] : "/tmp/AppIcon_1024.png";
    const int size = 1024;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(NULL, size, size, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    if (!ctx) return 1;

    CGContextSetAllowsAntialiasing(ctx, true);
    CGContextSetShouldAntialias(ctx, true);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);

    CGRect bgRect = CGRectMake(100, 100, 824, 824);
    CGFloat bgRad = 186;
    CGPathRef bgPath = create_rounded_rect(bgRect, bgRad);

    CGContextSaveGState(ctx);
    CGColorRef shCol = rgba(cs, 0, 0, 0, 0.34);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -18), 34, shCol);
    CGColorRef bgFill = rgba(cs, 0.12, 0.12, 0.14, 1.0);
    CGContextAddPath(ctx, bgPath);
    CGContextSetFillColorWithColor(ctx, bgFill);
    CGContextFillPath(ctx);
    CGColorRelease(shCol);
    CGColorRelease(bgFill);
    CGContextRestoreGState(ctx);

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, bgPath);
    CGContextClip(ctx);

    CGFloat bgComps[8] = {0.23, 0.24, 0.27, 1.0,  0.11, 0.11, 0.13, 1.0};
    CGFloat locs[2] = {0.0, 1.0};
    CGGradientRef bgGrad = CGGradientCreateWithColorComponents(cs, bgComps, locs, 2);
    CGContextDrawLinearGradient(ctx, bgGrad, CGPointMake(512, CGRectGetMaxY(bgRect)), CGPointMake(512, CGRectGetMinY(bgRect)), 0);
    CGGradientRelease(bgGrad);

    CGFloat sheenComps[8] = {1.0, 1.0, 1.0, 0.14,  1.0, 1.0, 1.0, 0.0};
    CGGradientRef sheenGrad = CGGradientCreateWithColorComponents(cs, sheenComps, locs, 2);
    CGContextDrawRadialGradient(ctx, sheenGrad, CGPointMake(512, 920), 0, CGPointMake(512, 820), 540, kCGGradientDrawsBeforeStartLocation);
    CGGradientRelease(sheenGrad);

    CGRect lipRect = CGRectMake(184, 694, 656, 112);
    CGPathRef lipPath = create_rounded_rect(lipRect, 34);
    CGContextSaveGState(ctx);
    CGColorRef lipSh = rgba(cs, 0, 0, 0, 0.35);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -8), 18, lipSh);
    CGColorRef lipBase = rgba(cs, 0.32, 0.33, 0.37, 1.0);
    CGContextAddPath(ctx, lipPath);
    CGContextSetFillColorWithColor(ctx, lipBase);
    CGContextFillPath(ctx);
    CGColorRelease(lipSh);
    CGColorRelease(lipBase);
    CGContextRestoreGState(ctx);

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, lipPath);
    CGContextClip(ctx);
    CGFloat lipComps[8] = {0.44, 0.45, 0.50, 1.0,  0.24, 0.25, 0.28, 1.0};
    CGGradientRef lipGrad = CGGradientCreateWithColorComponents(cs, lipComps, locs, 2);
    CGContextDrawLinearGradient(ctx, lipGrad, CGPointMake(512, CGRectGetMaxY(lipRect)), CGPointMake(512, CGRectGetMinY(lipRect)), 0);
    CGGradientRelease(lipGrad);
    CGContextRestoreGState(ctx);
    CGPathRelease(lipPath);

    CGContextSaveGState(ctx);
    CGColorRef ledGlow = rgba(cs, 0.20, 0.85, 0.45, 0.85);
    CGColorRef ledCol  = rgba(cs, 0.24, 0.86, 0.46, 1.0);
    CGContextSetShadowWithColor(ctx, CGSizeZero, 12, ledGlow);
    CGContextSetFillColorWithColor(ctx, ledCol);
    CGContextFillEllipseInRect(ctx, CGRectMake(222, 742, 22, 22));
    CGColorRelease(ledGlow);
    CGColorRelease(ledCol);
    CGContextRestoreGState(ctx);

    CGPathRef slotPath = create_rounded_rect(CGRectMake(218, 704, 588, 22), 11);
    CGColorRef slotCol = rgba(cs, 0.06, 0.06, 0.07, 1.0);
    CGContextAddPath(ctx, slotPath);
    CGContextSetFillColorWithColor(ctx, slotCol);
    CGContextFillPath(ctx);
    CGPathRelease(slotPath);
    CGColorRelease(slotCol);

    CGRect labelRect = CGRectMake(244, 204, 536, 508);
    CGPathRef labelPath = create_rounded_rect(labelRect, 34);
    CGContextSaveGState(ctx);
    CGColorRef lblSh = rgba(cs, 0, 0, 0, 0.45);
    CGColorRef lblCol = rgba(cs, 0.99, 0.99, 1.0, 1.0);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -18), 32, lblSh);
    CGContextAddPath(ctx, labelPath);
    CGContextSetFillColorWithColor(ctx, lblCol);
    CGContextFillPath(ctx);
    CGColorRelease(lblSh);
    CGColorRelease(lblCol);
    CGContextRestoreGState(ctx);

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, labelPath);
    CGContextClip(ctx);

    CGFloat exitComps[8] = {0, 0, 0, 0.16,  0, 0, 0, 0.0};
    CGGradientRef exitGrad = CGGradientCreateWithColorComponents(cs, exitComps, locs, 2);
    CGContextDrawLinearGradient(ctx, exitGrad, CGPointMake(512, CGRectGetMaxY(labelRect)), CGPointMake(512, CGRectGetMaxY(labelRect) - 46), 0);
    CGGradientRelease(exitGrad);

    CGRect gridRect = CGRectMake(CGRectGetMinX(labelRect) + 34, CGRectGetMinY(labelRect) + 42, labelRect.size.width - 68, labelRect.size.height - 98);
    CGFloat midX = CGRectGetMidX(gridRect), midY = CGRectGetMidY(gridRect);
    CGRect tlCell = CGRectMake(CGRectGetMinX(gridRect), midY, gridRect.size.width / 2.0, gridRect.size.height / 2.0);
    CGRect trCell = CGRectMake(midX, midY, gridRect.size.width / 2.0, gridRect.size.height / 2.0);
    CGRect blCell = CGRectMake(CGRectGetMinX(gridRect), CGRectGetMinY(gridRect), gridRect.size.width / 2.0, gridRect.size.height / 2.0);
    CGRect brCell = CGRectMake(midX, CGRectGetMinY(gridRect), gridRect.size.width / 2.0, gridRect.size.height / 2.0);

    CGColorRef tintCol = rgba(cs, 0.04, 0.52, 1.0, 0.13);
    CGContextSetFillColorWithColor(ctx, tintCol);
    CGContextFillRect(ctx, tlCell);
    CGColorRelease(tintCol);

    CGContextSaveGState(ctx);
    CGColorRef dashCol = rgba(cs, 0.14, 0.14, 0.17, 0.85);
    CGContextSetStrokeColorWithColor(ctx, dashCol);
    CGContextSetLineWidth(ctx, 7.5);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGFloat dashLens[2] = {22, 16};
    CGContextSetLineDash(ctx, 0, dashLens, 2);
    CGContextMoveToPoint(ctx, midX, CGRectGetMinY(gridRect));
    CGContextAddLineToPoint(ctx, midX, CGRectGetMaxY(gridRect));
    CGContextMoveToPoint(ctx, CGRectGetMinX(gridRect), midY);
    CGContextAddLineToPoint(ctx, CGRectGetMaxX(gridRect), midY);
    CGContextStrokePath(ctx);
    CGColorRelease(dashCol);

    CGColorRef outerDashCol = rgba(cs, 0.14, 0.14, 0.17, 0.35);
    CGContextSetStrokeColorWithColor(ctx, outerDashCol);
    CGContextSetLineWidth(ctx, 5.5);
    CGFloat outerLens[2] = {18, 16};
    CGContextSetLineDash(ctx, 0, outerLens, 2);
    CGPathRef gridPath = create_rounded_rect(gridRect, 14);
    CGContextAddPath(ctx, gridPath);
    CGContextStrokePath(ctx);
    CGPathRelease(gridPath);
    CGColorRelease(outerDashCol);
    CGContextRestoreGState(ctx);

    CGContextSaveGState(ctx);
    CGColorRef selCol = rgba(cs, 0.04, 0.52, 1.0, 0.95);
    CGContextSetStrokeColorWithColor(ctx, selCol);
    CGContextSetLineWidth(ctx, 8);
    CGPathRef tlPath = create_rounded_rect(CGRectInset(tlCell, 3, 3), 12);
    CGContextAddPath(ctx, tlPath);
    CGContextStrokePath(ctx);
    CGPathRelease(tlPath);
    CGColorRelease(selCol);
    CGContextRestoreGState(ctx);

    draw_tile_bars(ctx, cs, tlCell, 1, 1);
    draw_tile_bars(ctx, cs, trCell, 0, 0);
    draw_tile_bars(ctx, cs, blCell, 0, 0);
    draw_tile_bars(ctx, cs, brCell, 0, 1);

    CGContextRestoreGState(ctx);
    CGPathRelease(labelPath);

    CGPathRef rimPath = create_rounded_rect(CGRectInset(bgRect, 2, 2), bgRad - 2);
    CGColorRef rimCol = rgba(cs, 1.0, 1.0, 1.0, 0.14);
    CGContextAddPath(ctx, rimPath);
    CGContextSetStrokeColorWithColor(ctx, rimCol);
    CGContextSetLineWidth(ctx, 4);
    CGContextStrokePath(ctx);
    CGPathRelease(rimPath);
    CGColorRelease(rimCol);

    CGContextRestoreGState(ctx);
    CGPathRelease(bgPath);

    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)outPath, strlen(outPath), false);
    CGImageDestinationRef dest = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
    if (!dest) return 1;
    CGImageDestinationAddImage(dest, img, NULL);
    if (!CGImageDestinationFinalize(dest)) return 1;
    CFRelease(dest); CFRelease(url); CGImageRelease(img); CGContextRelease(ctx); CGColorSpaceRelease(cs);
    return 0;
}
EOF

clang -O2 -Wall -o "$TMP_DIR/make_icon" "$TMP_DIR/make_icon.c" -framework CoreGraphics -framework ImageIO -framework CoreFoundation
"$TMP_DIR/make_icon" "$TMP_DIR/icon_1024.png"
for sz in 16 32 64 128 256 512; do
  sips -z "$sz" "$sz" "$TMP_DIR/icon_1024.png" --out "$TMP_DIR/iconset/icon_${sz}.png" >/dev/null
done

/usr/bin/python3 - "$TMP_DIR" <<'PY'
import struct, pathlib, sys
base = pathlib.Path(sys.argv[1])
ic = base / "iconset"
entries = [
    (b"icp4", ic / "icon_16.png"),
    (b"icp5", ic / "icon_32.png"),
    (b"icp6", ic / "icon_64.png"),
    (b"ic07", ic / "icon_128.png"),
    (b"ic08", ic / "icon_256.png"),
    (b"ic09", ic / "icon_512.png"),
    (b"ic10", base / "icon_1024.png"),
    (b"ic11", ic / "icon_32.png"),
    (b"ic12", ic / "icon_64.png"),
    (b"ic13", ic / "icon_256.png"),
    (b"ic14", ic / "icon_512.png"),
]
body = b"".join(tag + struct.pack(">I", len(p.read_bytes()) + 8) + p.read_bytes() for tag, p in entries)
out = base / "DYMO Label Studio.app" / "Contents" / "Resources" / "AppIcon.icns"
out.write_bytes(b"icns" + struct.pack(">I", len(body) + 8) + body)
PY

cat <<'EOF' > "$TMP_DIR/DYMO Label Studio.app/Contents/Info.plist"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key>
  <string>en</string>
  <key>CFBundleDisplayName</key>
  <string>DYMO Label Studio</string>
  <key>CFBundleExecutable</key>
  <string>launch</string>
  <key>CFBundleIconFile</key>
  <string>AppIcon</string>
  <key>CFBundleIdentifier</key>
  <string>com.dymo-studio.app</string>
  <key>CFBundleInfoDictionaryVersion</key>
  <string>6.0</string>
  <key>CFBundleName</key>
  <string>DYMO Label Studio</string>
  <key>CFBundlePackageType</key>
  <string>APPL</string>
  <key>CFBundleShortVersionString</key>
  <string>1.0</string>
  <key>CFBundleVersion</key>
  <string>1</string>
  <key>LSMinimumSystemVersion</key>
  <string>13.0</string>
  <key>LSUIElement</key>
  <true/>
  <key>NSHighResolutionCapable</key>
  <true/>
</dict>
</plist>
EOF

plutil -lint "$TMP_DIR/DYMO Label Studio.app/Contents/Info.plist"
mkdir -p "$HOME/Applications"
rm -rf "$APP_DIR"
cp -R "$TMP_DIR/DYMO Label Studio.app" "$APP_DIR"
codesign --force --deep --sign - "$APP_DIR"
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP_DIR"
echo "Installed $APP_DIR"
