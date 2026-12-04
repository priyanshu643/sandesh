import AVFoundation
import Foundation
import UserNotifications

// iOS pauses an app soon after you leave it, and a paused app can't hear
// messages, calls or file offers. Playing silence keeps Sandesh awake, the
// way a music app stays awake. It mixes with your music and makes no sound,
// but it does use some battery, so it can be turned off in Account.
final class BackgroundKeeper {
    private let engine = AVAudioEngine()
    private let player = AVAudioPlayerNode()
    private var running = false

    func start() {
        guard !running else { return }
        let session = AVAudioSession.sharedInstance()
        do {
            try session.setCategory(.playback, mode: .default, options: [.mixWithOthers])
            try session.setActive(true)
            let format = AVAudioFormat(standardFormatWithSampleRate: 44100, channels: 1)!
            guard let silence = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: 44100) else { return }
            silence.frameLength = 44100
            engine.attach(player)
            engine.connect(player, to: engine.mainMixerNode, format: format)
            engine.mainMixerNode.outputVolume = 0
            try engine.start()
            player.scheduleBuffer(silence, at: nil, options: .loops)
            player.play()
            running = true
        } catch {
            running = false
        }
    }

    func stop() {
        guard running else { return }
        player.stop()
        engine.stop()
        engine.detach(player)
        running = false
    }
}

// Local notifications: a message, a file or a call while Sandesh isn't on
// screen (or is showing a different chat). Tapping one opens that chat.
final class Notifier: NSObject, UNUserNotificationCenterDelegate {
    static let shared = Notifier()
    var onOpen: (String) -> Void = { _ in }
    var shouldShowInForeground: (String) -> Bool = { _ in true }

    func setUp() {
        let center = UNUserNotificationCenter.current()
        center.delegate = self
        center.requestAuthorization(options: [.alert, .sound, .badge]) { _, _ in }
    }

    func post(id: String, chat: String, title: String, body: String, call: Bool = false) {
        let content = UNMutableNotificationContent()
        content.title = title
        content.body = body
        content.sound = .default
        if call { content.interruptionLevel = .timeSensitive }
        content.threadIdentifier = chat
        content.userInfo = ["chat": chat]
        UNUserNotificationCenter.current().add(UNNotificationRequest(identifier: id, content: content, trigger: nil))
    }

    func clear(chat: String) {
        let center = UNUserNotificationCenter.current()
        center.getDeliveredNotifications { delivered in
            let ids = delivered.filter { $0.request.content.threadIdentifier == chat }.map(\.request.identifier)
            center.removeDeliveredNotifications(withIdentifiers: ids)
        }
    }

    func userNotificationCenter(_ center: UNUserNotificationCenter, willPresent notification: UNNotification,
                                withCompletionHandler completionHandler: @escaping (UNNotificationPresentationOptions) -> Void) {
        let chat = notification.request.content.threadIdentifier
        let show = Thread.isMainThread ? shouldShowInForeground(chat) : DispatchQueue.main.sync { shouldShowInForeground(chat) }
        completionHandler(show ? [.banner, .sound, .list] : [])
    }

    func userNotificationCenter(_ center: UNUserNotificationCenter, didReceive response: UNNotificationResponse,
                                withCompletionHandler completionHandler: @escaping () -> Void) {
        if let chat = response.notification.request.content.userInfo["chat"] as? String {
            DispatchQueue.main.async { self.onOpen(chat) }
        }
        completionHandler()
    }
}

// Asks GitHub, at launch and twice a day, whether a newer Sandesh is out.
// That's the only thing Sandesh sends to the internet.
enum Updates {
    static let current = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "0"

    static func latest() async -> (version: String, url: String)? {
        var request = URLRequest(url: URL(string: "https://api.github.com/repos/priyanshu643/sandesh/releases/latest")!)
        request.setValue("Sandesh", forHTTPHeaderField: "User-Agent")
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        request.timeoutInterval = 20
        guard let (data, _) = try? await URLSession.shared.data(for: request),
              let release = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any],
              var tag = release["tag_name"] as? String, release["draft"] as? Bool != true,
              release["prerelease"] as? Bool != true else { return nil }
        if tag.hasPrefix("v") { tag.removeFirst() }
        guard isNewer(tag, than: current) else { return nil }
        return (tag, release["html_url"] as? String ?? "https://github.com/priyanshu643/sandesh/releases/latest")
    }

    static func isNewer(_ a: String, than b: String) -> Bool {
        let x = a.split(separator: ".").map { Int($0) ?? 0 }, y = b.split(separator: ".").map { Int($0) ?? 0 }
        for i in 0..<max(x.count, y.count) {
            let p = i < x.count ? x[i] : 0, q = i < y.count ? y[i] : 0
            if p != q { return p > q }
        }
        return false
    }
}
