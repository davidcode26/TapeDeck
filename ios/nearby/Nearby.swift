// While the app listens for music in the room (src/audio/ear.h) the lock screen and the Dynamic Island say so, and show the song it hears: a Live
// Activity. On a Mac it is in the menu bar, from macOS 27.3. Both the app and its little extension, which draws it, are built with this file;
// NEARBY_WIDGET: the extension.
import ActivityKit
import Foundation

@available(macOS 27.3, *)
struct NearbyAttributes: ActivityAttributes {
    struct ContentState: Codable, Hashable {
        var title = "", artist = ""                 // "": listening, nothing recognized
        var cover: Data?                            // small: iOS takes 4 KB for all of it
        var begin: Date?                            // when it began in the room, once that is known
        var length: TimeInterval = 0
        var lending = false                         // another device plays songs from this phone
        var span: ClosedRange<Date>? { begin.flatMap { length > 0 ? $0...$0.addingTimeInterval(length) : nil } }
    }
}

#if NEARBY_WIDGET
import ImageIO
import SwiftUI
import WidgetKit

private let amber = Color(red: 1, green: 0.706, blue: 0.227)

/* The cassette of the app's icon */
private struct Tape: View {
    let width: CGFloat
    var body: some View {
        Canvas { c, s in
            let u = s.width / 46                                     // it is 46 x 30
            func box(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat, _ color: Color) {
                c.fill(Path(roundedRect: CGRect(x: x * u, y: y * u, width: w * u, height: h * u), cornerRadius: r * u), with: .color(color))
            }
            let cream = Color(red: 0.95, green: 0.91, blue: 0.82), dark = Color(red: 0.17, green: 0.165, blue: 0.18)
            box(0, 0, 46, 30, 3.5, amber)
            box(1.5, 1.5, 43, 27, 2.5, dark)
            box(4, 4, 38, 17, 1.5, cream)
            box(4, 7, 38, 2, 0, Color(red: 0.85, green: 0.25, blue: 0.18))
            box(4, 9, 38, 2, 0, amber)
            box(10, 11.5, 26, 8, 4, dark)
            for x in [15.5, 30.5] as [CGFloat] { box(x - 3, 12.5, 6, 6, 3, .white); box(x - 1.3, 14.2, 2.6, 2.6, 1.3, dark) }
            box(12, 24, 22, 4.5, 1, Color(red: 0.4, green: 0.39, blue: 0.42))
        }
        .frame(width: width, height: width * 30 / 46)
        .accessibilityLabel("Tape Deck")
    }
}

private struct Cover: View {
    let state: NearbyAttributes.ContentState
    let size: CGFloat
    @Environment(\.displayScale) private var scale

    /* iOS draws none of it if a picture has more pixels than its place */
#if os(macOS)
    private func fitted(_ d: Data) -> Image? {
        guard let s = CGImageSourceCreateWithData(d as CFData, nil),
              let i = CGImageSourceCreateThumbnailAtIndex(s, 0, [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: Int(size * scale)] as CFDictionary) else { return nil }
        return Image(decorative: i, scale: scale)
    }
#else
    private func fitted(_ d: Data) -> Image? {
        guard let i = UIImage(data: d) else { return nil }
        let most = (size * scale).rounded(.down), k = min(1, most / max(i.size.width * i.scale, i.size.height * i.scale))
        let f = UIGraphicsImageRendererFormat()
        f.scale = 1
        f.opaque = true
        f.preferredRange = .standard
        let to = CGSize(width: (i.size.width * i.scale * k).rounded(.down), height: (i.size.height * i.scale * k).rounded(.down))
        return Image(uiImage: UIGraphicsImageRenderer(size: to, format: f).image { _ in i.draw(in: CGRect(origin: .zero, size: to)) })
    }
#endif

    var body: some View {
        if let d = state.cover, let i = fitted(d) {
            i.resizable().interpolation(.high).aspectRatio(contentMode: .fill).frame(width: size, height: size)
                .clipShape(RoundedRectangle(cornerRadius: size / 8))
        } else {
            Tape(width: size)
        }
    }
}

/* In the Dynamic Island and the menu bar: the cassette, and the cover of a song it hears */
private struct Small: View {
    let state: NearbyAttributes.ContentState
#if os(macOS)
    private let tape: CGFloat = 24, cover: CGFloat = 18
#else
    private let tape: CGFloat = 26, cover: CGFloat = 24
#endif
    var body: some View { Group { if state.cover == nil { Tape(width: tape) } else { Cover(state: state, size: cover) } }.unredacted() }
}

private struct Words: View {
    let state: NearbyAttributes.ContentState
    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            if state.title.isEmpty {
                Text("Listening for music").font(.headline)
                Text("Songs of your library that play nearby go into the history").font(.caption).foregroundStyle(.secondary)
            } else {
                Text(state.title).font(.headline).lineLimit(2)
                Text(state.artist).font(.subheadline).foregroundStyle(.secondary).lineLimit(1)
            }
        }
    }
}

/* Another device plays songs from this one: no more than that */
#if os(macOS)
private let here = "Mac"
#else
private let here = "iPhone"
#endif
private struct Lending: View {
    var body: some View { Image(systemName: "dot.radiowaves.left.and.right").foregroundStyle(amber).accessibilityLabel("Another device plays from this \(here)") }
}

/* How far the song is, and how much of it is left. iOS moves both by itself, so nothing has to be sent while it plays */
private struct Progress: View {
    let span: ClosedRange<Date>
    var body: some View {
        HStack(spacing: 8) {
            ProgressView(timerInterval: span, countsDown: false, label: { EmptyView() }, currentValueLabel: { EmptyView() }).tint(amber)
            Text(timerInterval: span, countsDown: true).font(.caption).monospacedDigit().foregroundStyle(amber)
                .multilineTextAlignment(.trailing).frame(width: span.upperBound.timeIntervalSince(span.lowerBound) < 3600 ? 36 : 54, alignment: .trailing)
        }
    }
}

private let today = URL(string: "tapedeck:history")     // both main.m: a tap opens today's page of the history

@main
struct NearbyWidget: Widget {
    var body: some WidgetConfiguration {
        ActivityConfiguration(for: NearbyAttributes.self) { c in
            HStack(spacing: 14) {
                Cover(state: c.state, size: 58)
                VStack(alignment: .leading, spacing: 6) {
                    Words(state: c.state)
                    if let s = c.state.span { Progress(span: s) }
                }
                Spacer(minLength: 0)
                VStack(spacing: 8) {
                    if c.state.cover != nil { Tape(width: 32) }
                    Image(systemName: "mic.fill").font(.title3).foregroundStyle(amber)
                    if c.state.lending { Lending().font(.footnote) }
                }
            }
            .padding(16)
            .foregroundStyle(.white)
            .unredacted()                           // the phone showed grey bars for the words, unlocked, too
            .activityBackgroundTint(Color(red: 0.1, green: 0.098, blue: 0.114))
            .activitySystemActionForegroundColor(amber)
            .widgetURL(today)
        } dynamicIsland: { c in
            DynamicIsland {
                DynamicIslandExpandedRegion(.leading) { Cover(state: c.state, size: 52).unredacted() }
                DynamicIslandExpandedRegion(.trailing) {
                    VStack(spacing: 6) {
                        Image(systemName: "mic.fill").font(.title2).foregroundStyle(amber)
                        if c.state.lending { Lending().font(.footnote) }
                    }
                }
                DynamicIslandExpandedRegion(.center) { Words(state: c.state).unredacted() }
                DynamicIslandExpandedRegion(.bottom) { if let s = c.state.span { Progress(span: s).unredacted() } }
            } compactLeading: {
                Small(state: c.state)                       // on a Mac the title is beside it: ../nearby.m
            } compactTrailing: {
#if os(macOS)
                if c.state.title.isEmpty { Image(systemName: "mic.fill").foregroundStyle(amber) }
#else
                Image(systemName: "mic.fill").foregroundStyle(amber)
#endif
            } minimal: {
                Small(state: c.state)
            }
            .widgetURL(today)
        }
    }
}

#else
@available(macOS 27.3, *)
private var shown: Activity<NearbyAttributes>?      // on the main thread, all of it
private var tail: Task<Void, Never>?                // one after the other

private func then(_ what: @escaping () async -> Void) {
    let before = tail
    tail = Task { await before?.value; await what() }
}

/* Main thread. begin: seconds since 1970, 0: not known. false: iOS doesn't allow it, or not now: a new one can only be begun with the app on the screen */
@_cdecl("ios_nearby_show")
func nearbyShow(_ title: UnsafePointer<CChar>, _ artist: UnsafePointer<CChar>, _ cover: UnsafeRawPointer?, _ n: Int, _ begin: Double, _ length: Double, _ lending: Bool) -> Bool {
    guard #available(macOS 27.3, *) else { return false }
    let state = NearbyAttributes.ContentState(title: String(cString: title), artist: String(cString: artist), cover: cover.map { Data(bytes: $0, count: n) },
                                                begin: begin > 0 ? Date(timeIntervalSince1970: begin) : nil, length: length, lending: lending)
    if let a = shown, a.activityState == .active {
        /* no alert with it, which would open it on a Mac: macOS 27.3 plays its own tone with that, whatever sound is asked for */
        then { await a.update(ActivityContent(state: state, staleDate: nil)) }
        return true
    }
    guard ActivityAuthorizationInfo().areActivitiesEnabled else { fputs("nearby: Live Activities are switched off\n", stderr); return false }
    do { shown = try Activity.request(attributes: NearbyAttributes(), content: ActivityContent(state: state, staleDate: nil)) } catch { fputs("nearby: \(error)\n", stderr); shown = nil; return false }
    return true
}

/* Also what an app that was thrown out has left there */
@_cdecl("ios_nearby_end")
func nearbyEnd() {
    guard #available(macOS 27.3, *) else { return }
    shown = nil
    for a in Activity<NearbyAttributes>.activities { then { await a.end(nil, dismissalPolicy: .immediate) } }
}

/* false: gone, by iOS after 8 hours or wiped away by the user */
@_cdecl("ios_nearby_there")
func nearbyThere() -> Bool {
    guard #available(macOS 27.3, *) else { return false }
    return shown?.activityState == .active
}

#if os(macOS)
/* The app quits: macOS would leave it in the menu bar */
@_cdecl("ios_nearby_quit")
func nearbyQuit() {
    let gone = DispatchSemaphore(value: 0)
    nearbyEnd()
    then { gone.signal() }
    _ = gone.wait(timeout: .now() + 1)
}
#endif
#endif
