// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

import AppKit

// Run from the project root after replacing the texture or app icon.
let directory = URL(fileURLWithPath: FileManager.default.currentDirectoryPath)
let assets = directory.appendingPathComponent(".CI/installer-art")
let resources = directory.appendingPathComponent("resources")
guard let texture = NSImage(contentsOf: assets.appendingPathComponent("texture.png")),
      let icon = NSImage(contentsOf: resources.appendingPathComponent("icon.png")) else {
    fatalError("The installer texture or MuggyRino icon is missing")
}

func ink(_ hex: UInt32, alpha: CGFloat = 1) -> NSColor {
    NSColor(srgbRed: CGFloat((hex >> 16) & 255) / 255,
            green: CGFloat((hex >> 8) & 255) / 255,
            blue: CGFloat(hex & 255) / 255, alpha: alpha)
}

func fill(_ rect: NSRect, radius: CGFloat, color: NSColor, edge: NSColor? = nil) {
    let path = NSBezierPath(roundedRect: rect, xRadius: radius, yRadius: radius)
    color.setFill()
    path.fill()
    if let edge {
        edge.setStroke()
        path.lineWidth = 1
        path.stroke()
    }
}

func write(_ name: URL, width: Int, height: Int, draw: (NSRect) -> Void) throws {
    let size = NSSize(width: width, height: height)
    let image = NSImage(size: size)
    image.lockFocusFlipped(true)
    NSGraphicsContext.current?.imageInterpolation = .high
    draw(NSRect(origin: .zero, size: size))
    image.unlockFocus()
    guard let raster = image.tiffRepresentation.flatMap(NSBitmapImageRep.init(data:)),
          let data = raster.representation(using: .png, properties: [:]) else {
        fatalError("Could not render \(name.lastPathComponent)")
    }
    try data.write(to: name, options: .atomic)
}

func backdrop(_ frame: NSRect, horizontalAnchor: CGFloat = 0.5) {
    let scale = max(frame.width / texture.size.width, frame.height / texture.size.height)
    let width = frame.width / scale
    let height = frame.height / scale
    let source = NSRect(x: (texture.size.width - width) * horizontalAnchor,
                        y: 0, width: width, height: height)
    texture.draw(in: frame, from: source, operation: .copy, fraction: 1,
                 respectFlipped: true, hints: nil)
}

func text(_ value: String, at point: NSPoint, size: CGFloat, weight: NSFont.Weight, color: NSColor) {
    (value as NSString).draw(at: point, withAttributes: [
        .font: NSFont.systemFont(ofSize: size, weight: weight), .foregroundColor: color,
    ])
}

func drawIcon(in frame: NSRect) {
    icon.draw(in: frame, from: .zero, operation: .sourceOver, fraction: 1,
              respectFlipped: true, hints: nil)
}

func spectrum(_ rect: NSRect) {
    let stops = [ink(0xc290f9), ink(0xf5a9e1), ink(0x91d8ff), ink(0xaef4da)]
    if let gradient = NSGradient(colors: stops) {
        gradient.draw(in: NSBezierPath(roundedRect: rect, xRadius: 4, yRadius: 4), angle: 0)
    }
}

// Finder places the real icons over these two pads. Keep the centers in sync
// with .CI/muggyrino-dmg.py.
try write(assets.appendingPathComponent("mac-background.png"), width: 624, height: 380) { frame in
    backdrop(frame)
    text("MuggyRino", at: NSPoint(x: 40, y: 35), size: 31, weight: .bold, color: ink(0xf5f6fa))
    text("Drag MuggyRino into Applications.", at: NSPoint(x: 41, y: 83), size: 16,
         weight: .medium, color: ink(0xd0d8e8))
    fill(NSRect(x: 41, y: 122, width: 542, height: 1), radius: 0, color: ink(0xc8cde2, alpha: 0.22))
    for center: CGFloat in [155, 469] {
        fill(NSRect(x: center - 93, y: 151, width: 186, height: 151), radius: 21,
             color: ink(0x1c2230, alpha: 0.9), edge: ink(0xbac3e8, alpha: 0.26))
        fill(NSRect(x: center - 73, y: 256, width: 146, height: 34), radius: 10,
             color: ink(0x747581))
    }
    spectrum(NSRect(x: 269, y: 214, width: 81, height: 7))
    let tip = NSBezierPath()
    tip.move(to: NSPoint(x: 343, y: 205))
    tip.line(to: NSPoint(x: 358, y: 217.5))
    tip.line(to: NSPoint(x: 343, y: 230))
    tip.lineWidth = 5
    tip.lineCapStyle = .round
    tip.lineJoinStyle = .round
    ink(0xaef4da).setStroke()
    tip.stroke()
    text("Open it from Applications after copying.", at: NSPoint(x: 41, y: 319), size: 13,
         weight: .regular, color: ink(0xd8ddee))
}

// Inno Setup's side panel uses the 164:314 aspect ratio at every DPI.
try write(assets.appendingPathComponent("windows-wizard.png"), width: 328, height: 628) { frame in
    backdrop(frame, horizontalAnchor: 0.86)
    for size: CGFloat in [244, 216] {
        fill(NSRect(x: (frame.width - size) / 2, y: 237 - size / 2, width: size, height: size),
             radius: size / 4, color: ink(0x171d2b, alpha: 0.40), edge: ink(0xc5afe9, alpha: 0.25))
    }
    drawIcon(in: NSRect(x: 70, y: 143, width: 188, height: 188))
    spectrum(NSRect(x: 81, y: 420, width: 166, height: 5))
}

try write(resources.appendingPathComponent("installer/banner.png"), width: 624, height: 152) { frame in
    backdrop(frame, horizontalAnchor: 0.92)
    fill(NSRect(x: 27, y: 22, width: 108, height: 108), radius: 24,
         color: ink(0x171d28), edge: ink(0xb8c7e2, alpha: 0.25))
    drawIcon(in: NSRect(x: 36, y: 31, width: 90, height: 90))
    spectrum(NSRect(x: 159, y: 74, width: 56, height: 4))
}
