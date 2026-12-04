// swift-tools-version: 6.2

import PackageDescription

let package = Package(
    name: "Sandesh",
    platforms: [
        .iOS("26.0"),
    ],
    products: [
        // xtool builds the app from this one library.
        .library(name: "Sandesh", targets: ["Sandesh"]),
    ],
    targets: [
        .target(name: "Sandesh"),
    ],
    swiftLanguageModes: [.v5]
)
