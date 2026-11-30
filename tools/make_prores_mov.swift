import Foundation
import AVFoundation
import CoreGraphics
import ImageIO

// Usage: make_prores_mov <output.mov> <fps> <frame0.png> [frame1.png ...]
// Encodes an image sequence into a broadcast-grade 10-bit Apple ProRes 422 HQ (.mov)
// video using macOS hardware-accelerated AVFoundation (zero external dependencies).

guard CommandLine.arguments.count >= 4 else {
    fputs("Usage: make_prores_mov <output.mov> <fps> <frame0.png> [frame1.png ...]\n", stderr)
    exit(1)
}

let outPath = CommandLine.arguments[1]
let fps = Double(CommandLine.arguments[2]) ?? 10.0
let imagePaths = Array(CommandLine.arguments.dropFirst(3))

func loadCGImage(_ path: String) -> CGImage? {
    let url = URL(fileURLWithPath: path)
    guard let src = CGImageSourceCreateWithURL(url as CFURL, nil) else { return nil }
    return CGImageSourceCreateImageAtIndex(src, 0, nil)
}

guard let firstImg = loadCGImage(imagePaths[0]) else {
    fputs("Error: failed to read \(imagePaths[0])\n", stderr)
    exit(1)
}

let width = firstImg.width
let height = firstImg.height
let outURL = URL(fileURLWithPath: outPath)
try? FileManager.default.removeItem(at: outURL)

let writer = try AVAssetWriter(outputURL: outURL, fileType: .mov)
let settings: [String: Any] = [
    AVVideoCodecKey: AVVideoCodecType.proRes422HQ,
    AVVideoWidthKey: width,
    AVVideoHeightKey: height,
]
let input = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
input.expectsMediaDataInRealTime = false

let pbAttrs: [String: Any] = [
    kCVPixelBufferPixelFormatTypeKey as String: Int(kCVPixelFormatType_32BGRA),
    kCVPixelBufferWidthKey as String: width,
    kCVPixelBufferHeightKey as String: height,
]
let adaptor = AVAssetWriterInputPixelBufferAdaptor(
    assetWriterInput: input,
    sourcePixelBufferAttributes: pbAttrs
)

writer.add(input)
guard writer.startWriting() else {
    fputs("Error starting AVAssetWriter: \(writer.error?.localizedDescription ?? "unknown")\n", stderr)
    exit(1)
}
writer.startSession(atSourceTime: .zero)

let timescale: CMTimeScale = 60000
let frameDur = Int64(round(Double(timescale) / max(fps, 0.5)))
let colorSpace = CGColorSpaceCreateDeviceRGB()

for (idx, imgPath) in imagePaths.enumerated() {
    while !input.isReadyForMoreMediaData {
        usleep(2000)
    }
    guard let cgImg = (idx == 0 ? firstImg : loadCGImage(imgPath)) else {
        fputs("Warning: skipping unreadable \(imgPath)\n", stderr)
        continue
    }
    var pbOpt: CVPixelBuffer?
    guard let pool = adaptor.pixelBufferPool else {
        fputs("Error: nil pixelBufferPool\n", stderr)
        exit(1)
    }
    CVPixelBufferPoolCreatePixelBuffer(nil, pool, &pbOpt)
    guard let pb = pbOpt else {
        fputs("Error creating CVPixelBuffer\n", stderr)
        exit(1)
    }
    CVPixelBufferLockBaseAddress(pb, [])
    if let base = CVPixelBufferGetBaseAddress(pb),
       let ctx = CGContext(
           data: base,
           width: width,
           height: height,
           bitsPerComponent: 8,
           bytesPerRow: CVPixelBufferGetBytesPerRow(pb),
           space: colorSpace,
           bitmapInfo: CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
       ) {
        ctx.draw(cgImg, in: CGRect(x: 0, y: 0, width: width, height: height))
    }
    CVPixelBufferUnlockBaseAddress(pb, [])

    let pts = CMTime(value: Int64(idx) * frameDur, timescale: timescale)
    if !adaptor.append(pb, withPresentationTime: pts) {
        fputs("Error appending frame \(idx): \(writer.error?.localizedDescription ?? "unknown")\n", stderr)
        exit(1)
    }
}

input.markAsFinished()
let sema = DispatchSemaphore(value: 0)
writer.finishWriting { sema.signal() }
sema.wait()

if writer.status != .completed {
    fputs("AVAssetWriter failed: \(writer.error?.localizedDescription ?? "unknown")\n", stderr)
    exit(1)
}
print("Encoded Apple ProRes 422 HQ MOV: \(outPath) (\(width)x\(height) @ \(String(format: "%.2f", fps)) fps, \(imagePaths.count) frames)")
