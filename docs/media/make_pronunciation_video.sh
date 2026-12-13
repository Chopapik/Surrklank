#!/usr/bin/env bash
# Turns a spoken recording of "Surrklank" into docs/media/surrklank-pronunciation.mp4.
#
# Why MP4: GitHub does not play <audio> or audio files in a README, but it
# plays an MP4 dragged into the github.com editor (a user-attachments video
# player with sound). So the audio is wrapped in a still black-and-white
# title card.
#
# Usage: docs/media/make_pronunciation_video.sh <recording> [ipa-text]
#   <recording>  any audio ffmpeg reads (Voice Memos .m4a, .wav, .mp3, ...)
#   [ipa-text]   optional, shown under the name, e.g. "/ˈsur.klaŋk/"
#
# Steps: trim leading/trailing silence, normalise loudness, pad 0.3 s before
# and 0.5 s after, render the card (macOS Swift/CoreText, because this ffmpeg
# build has no drawtext), encode H.264 + AAC, length = audio length.
#
# Publishing: open README.md in the github.com web editor, drag the MP4 in,
# and keep the generated user-attachments URL on its own line.
set -euo pipefail

FFMPEG=${FFMPEG:-/opt/homebrew/bin/ffmpeg}
[[ $# -ge 1 && -f $1 ]] || { echo "Usage: $0 <recording> [ipa-text]" >&2; exit 1; }
in=$1
ipa=${2:-}
out="$(cd "$(dirname "$0")" && pwd)/surrklank-pronunciation.mp4"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Title card: black 1280x720, white "Surrklank", smaller IPA below.
cat > "$tmp/card.swift" <<'SWIFT'
import AppKit
let a = CommandLine.arguments
let (w, h) = (1280, 720)
let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                    space: CGColorSpaceCreateDeviceRGB(),
                    bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
ctx.setFillColor(CGColor(gray: 0, alpha: 1)); ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
func draw(_ text: String, font: String, size: CGFloat, baseline: CGFloat) {
    let f = CTFontCreateWithName(font as CFString, size, nil)
    let attrs: [NSAttributedString.Key: Any] = [
        .font: f, .foregroundColor: CGColor(gray: 1, alpha: 1)]
    let line = CTLineCreateWithAttributedString(NSAttributedString(string: text, attributes: attrs))
    let b = CTLineGetBoundsWithOptions(line, [])
    ctx.textPosition = CGPoint(x: (CGFloat(w) - b.width) / 2 - b.minX, y: baseline)
    CTLineDraw(line, ctx)
}
draw("Surrklank", font: "Helvetica", size: 160, baseline: 340)
if a.count > 2 && !a[2].isEmpty {
    draw(a[2], font: "ArialUnicodeMS", size: 64, baseline: 230)
}
let rep = NSBitmapImageRep(cgImage: ctx.makeImage()!)
try! rep.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: a[1]))
SWIFT
swift "$tmp/card.swift" "$tmp/card.png" "$ipa"

# Audio: silenceremove trims the start, areverse trims the end the same way.
trim='silenceremove=start_periods=1:start_threshold=-45dB:start_silence=0.05'
"$FFMPEG" -v error -y -i "$in" -vn -ac 1 -ar 44100 -af \
  "$trim,areverse,$trim,areverse,loudnorm=I=-16:TP=-1.5:LRA=11,adelay=300:all=1,apad=pad_dur=0.5" \
  "$tmp/audio.wav"

"$FFMPEG" -v error -y -loop 1 -framerate 25 -i "$tmp/card.png" -i "$tmp/audio.wav" \
  -c:v libx264 -tune stillimage -pix_fmt yuv420p -c:a aac -b:a 96k \
  -shortest -movflags +faststart "$out"
echo "wrote $out"
