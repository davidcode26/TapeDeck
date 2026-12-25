// What Siri and the Shortcuts app can ask of Tape Deck. In the car, where only apps with Apple's leave have a screen of their own, it is the way to
// start the music. Swift, as nearby/Nearby.swift is, because App Intents can't be had without it; the work is done in voice.m.
import AppIntents

struct NotPlaying: Error, CustomLocalizedStringResourceConvertible {
    let why: String
    var localizedStringResource: LocalizedStringResource { "\(why)" }
}

private func play(_ words: String) async throws {
    let why: String? = await withCheckedContinuation { done in
        DispatchQueue.global(qos: .userInitiated).async {
            var text = [CChar](repeating: 0, count: 300)
            done.resume(returning: ios_play(words, &text, text.count) ? nil : String(cString: text))
        }
    }
    if let why { throw NotPlaying(why: why) }
}

struct PlayTapeDeck: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Play Tape Deck"
    static let description = IntentDescription("Goes on with what you heard last.")
    func perform() async throws -> some IntentResult { try await play(""); return .result() }
}

struct PlayFromLibrary: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Play from Library"
    static let description = IntentDescription("Plays an artist, an album, a tape or a song.")
    static var parameterSummary: some ParameterSummary { Summary("Play \(\.$what)") }
    @Parameter(title: "Name", description: "An artist, an album, a tape or a song", requestValueDialog: "What would you like to hear?") var what: String
    func perform() async throws -> some IntentResult { try await play(what); return .result() }
}

struct TapeDeckShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: PlayTapeDeck(),
                    phrases: ["Start \(.applicationName)", "Resume \(.applicationName)", "Play \(.applicationName)", "Continue \(.applicationName)"],
                    shortTitle: "Play", systemImageName: "play.fill")
        AppShortcut(intent: PlayFromLibrary(),
                    phrases: ["Find music in \(.applicationName)", "Play something in \(.applicationName)", "Play music in \(.applicationName)", "Search \(.applicationName)"],
                    shortTitle: "Play from Library", systemImageName: "recordingtape")
    }
}
