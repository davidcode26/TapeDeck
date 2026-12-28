// What Siri and the Shortcuts app can ask of Tape Deck. In the car, where only apps with Apple's leave have a screen of their own, it is the way to
// start the music. Swift, as nearby/Nearby.swift is, because App Intents can't be had without it; the work is done in voice.m.
import AppIntents
import MediaIntents
import CoreSpotlight
import SwiftUI
import ImageIO
import UniformTypeIdentifiers
import os
#if canImport(UIKit)
import UIKit
#endif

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

// ---- The deck's keys ----
private func press(_ what: Int) async throws {
    let why: String? = await withCheckedContinuation { done in
        DispatchQueue.global(qos: .userInitiated).async {
            var text = [CChar](repeating: 0, count: 300)
            done.resume(returning: ios_key(Int32(what), &text, text.count) ? nil : String(cString: text))
        }
    }
    if let why { throw NotPlaying(why: why) }
}

// The app for the App Store (TD_STORE) has only the library: it can't record, and has no radio. Siri isn't told of either there
#if !TD_STORE
/// From the microphones. "Hey Siri" isn't heard while it records: it is stopped on the deck, or with the side button's Siri.
struct RecordTapeDeck: AppIntent {
    static let title: LocalizedStringResource = "Record"
    static let description = IntentDescription("Starts recording from the microphones.")
    func perform() async throws -> some IntentResult { try await press(Int(VOICE_REC)); return .result() }
}
#endif

struct NextSong: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Next Song"
#if TD_STORE
    static let description = IntentDescription("Skips to the next song.")
#else
    static let description = IntentDescription("Skips to the next song, or to the next radio station.")
#endif
    func perform() async throws -> some IntentResult { try await press(Int(VOICE_NEXT)); return .result() }
}

struct PreviousSong: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Previous Song"
    static let description = IntentDescription("Goes back to the start of the song, or to the song before it.")
    func perform() async throws -> some IntentResult { try await press(Int(VOICE_PREV)); return .result() }
}

struct StopTapeDeck: AppIntent {
    static let title: LocalizedStringResource = "Stop"
#if TD_STORE
    static let description = IntentDescription("Stops what plays.")
#else
    static let description = IntentDescription("Stops what plays or records.")
#endif
    func perform() async throws -> some IntentResult { try await press(Int(VOICE_STOP)); return .result() }
}

/// The songs played most, shuffled.
struct PlaySomething: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Play Something"
    static let description = IntentDescription("Shuffles the 100 songs you have played most. Those you played more often tend to come sooner.")
    func perform() async throws -> some IntentResult {
        let why: String? = await withCheckedContinuation { done in
            DispatchQueue.global(qos: .userInitiated).async {
                var text = [CChar](repeating: 0, count: 300)
                done.resume(returning: ios_play_item(Int32(VOICE_TAPE), VOICE_DECK, true, &text, text.count) ? nil : String(cString: text))
            }
        }
        if let why { throw NotPlaying(why: why) }
        return .result()
    }
}

/// Also what the deck hears in the room, which the system's own "what's playing" doesn't know of.
struct WhatsPlaying: AppIntent {
    static let title: LocalizedStringResource = "What's Playing"
    static let description = IntentDescription("Says the song that plays, or the one Tape Deck hears nearby.")
    func perform() async throws -> some IntentResult & ProvidesDialog {
        var text = [CChar](repeating: 0, count: 300)
        ios_now(&text, text.count)
        return .result(dialog: "\(String(cString: text))")
    }
}

struct TapeDeckShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: PlayTapeDeck(),
                    phrases: ["Start \(.applicationName)", "Resume \(.applicationName)", "Play \(.applicationName)", "Continue \(.applicationName)"],
                    shortTitle: "Play", systemImageName: "play.fill")
        AppShortcut(intent: PlayFromLibrary(),
                    phrases: ["Find music in \(.applicationName)", "Search \(.applicationName)"],
                    shortTitle: "Play from Library", systemImageName: "recordingtape")
        AppShortcut(intent: PlaySomething(),
                    phrases: ["Play something in \(.applicationName)", "Play music in \(.applicationName)", "Shuffle \(.applicationName)", "Play my favorites in \(.applicationName)"],
                    shortTitle: "Play Something", systemImageName: "shuffle")
        AppShortcut(intent: WhatsPlaying(),
                    phrases: ["What's playing in \(.applicationName)", "What is \(.applicationName) hearing", "What song is this in \(.applicationName)", "What does \(.applicationName) hear"],
                    shortTitle: "What's Playing", systemImageName: "waveform")
#if !TD_STORE
        AppShortcut(intent: RecordTapeDeck(),
                    phrases: ["Record with \(.applicationName)", "Record in \(.applicationName)", "Start recording in \(.applicationName)"],
                    shortTitle: "Record", systemImageName: "record.circle")
#endif
        AppShortcut(intent: NextSong(),
                    phrases: ["Next song in \(.applicationName)", "Skip in \(.applicationName)", "Next in \(.applicationName)"],
                    shortTitle: "Next", systemImageName: "forward.fill")
        AppShortcut(intent: PreviousSong(),
                    phrases: ["Previous song in \(.applicationName)", "Go back in \(.applicationName)", "Previous in \(.applicationName)"],
                    shortTitle: "Previous", systemImageName: "backward.fill")
#if TD_STORE
        AppShortcut(intent: StopTapeDeck(),
                    phrases: ["Stop \(.applicationName)"],
                    shortTitle: "Stop", systemImageName: "stop.fill")
#else
        AppShortcut(intent: StopTapeDeck(),
                    phrases: ["Stop \(.applicationName)", "Stop recording in \(.applicationName)"],
                    shortTitle: "Stop", systemImageName: "stop.fill")
#endif
    }
}

// ---- What the library has, as things Siri knows: artists, albums, songs and tapes, and playing one of them (iOS 27's audio schemas) ----
// Nothing is given to the system ahead of time: it asks with words, and voice.m looks in the library.

struct Found {
    let kind: Int32
    let id, title, artist, album: String
}

private func found(_ text: [CChar]) -> [Found] {
    String(cString: text).split(separator: "\n").compactMap { row in
        let f = row.split(separator: "\t", omittingEmptySubsequences: false).map(String.init)
        guard f.count == 5, let kind = Int32(f[0]) else { return nil }
        return Found(kind: kind, id: f[1], title: f[2], artist: f[3], album: f[4])
    }
}

private func find(_ words: String, _ kind: Int? = nil) async -> [Found] {
    let all: [Found] = await withCheckedContinuation { done in
        DispatchQueue.global(qos: .userInitiated).async {
            var text = [CChar](repeating: 0, count: 48 * 1200)
            ios_find(words, &text, text.count)
            done.resume(returning: found(text))
        }
    }
    return kind == nil ? all : all.filter { $0.kind == Int32(kind!) }
}

private func items(_ kind: Int, _ ids: [String]) async -> [Found] {
    await withCheckedContinuation { done in
        DispatchQueue.global(qos: .userInitiated).async {
            var all: [Found] = []
            for id in ids {
                var text = [CChar](repeating: 0, count: 1200)
                if ios_item(Int32(kind), id, &text, text.count) { all += found(text) }
            }
            done.resume(returning: all)
        }
    }
}

@available(iOS 27.0, macOS 27.0, *)
@AppEntity(schema: .audio.artist)
struct ArtistEntity {
    // the kind of thing, for Siri and for the phone's search, which lists each kind under a heading of its own
    static var typeDisplayRepresentation: TypeDisplayRepresentation { TypeDisplayRepresentation(name: "Artist", numericFormat: "\(placeholder: .int) artists") }
    static let defaultQuery = ArtistQuery()
    let id: String
    var name: String
    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(name)", subtitle: "Artist", image: picture(Int(VOICE_ARTIST))) }
    init(_ f: Found) { id = f.id; name = f.title }
    init(named: String) { id = named; name = named }

    struct ArtistQuery: EntityStringQuery {
        func entities(for ids: [String]) async throws -> [ArtistEntity] { await items(Int(VOICE_ARTIST), ids).map(ArtistEntity.init) }
        func entities(matching words: String) async throws -> [ArtistEntity] { await find(words, Int(VOICE_ARTIST)).map(ArtistEntity.init) }
    }
}

@available(iOS 27.0, macOS 27.0, *)
@AppEntity(schema: .audio.album)
struct AlbumEntity {
    // the kind of thing, for Siri and for the phone's search, which lists each kind under a heading of its own
    static var typeDisplayRepresentation: TypeDisplayRepresentation { TypeDisplayRepresentation(name: "Album", numericFormat: "\(placeholder: .int) albums") }
    static let defaultQuery = AlbumQuery()
    let id: String
    var title: String
    var artistName: String
    var artists: [ArtistEntity]
    var universalProductCode: String?
    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(title)", subtitle: artistName.isEmpty ? "Album" : "Album by \(artistName)", image: shown(Int(VOICE_ALBUM), id, "\(title)\t\(artistName)")) }
    init(_ f: Found) { id = f.id; title = f.title; artistName = f.artist; artists = f.artist.isEmpty ? [] : [ArtistEntity(named: f.artist)] }

    struct AlbumQuery: EntityStringQuery {
        func entities(for ids: [String]) async throws -> [AlbumEntity] { await items(Int(VOICE_ALBUM), ids).map(AlbumEntity.init) }
        func entities(matching words: String) async throws -> [AlbumEntity] { await find(words, Int(VOICE_ALBUM)).map(AlbumEntity.init) }
    }
}

@available(iOS 27.0, macOS 27.0, *)
@AppEntity(schema: .audio.song)
struct SongEntity {
    // the kind of thing, for Siri and for the phone's search, which lists each kind under a heading of its own
    static var typeDisplayRepresentation: TypeDisplayRepresentation { TypeDisplayRepresentation(name: "Song", numericFormat: "\(placeholder: .int) songs") }
    static let defaultQuery = SongQuery()
    let id: String
    var title: String
    var artistName: String
    var composerName: String?
    var albumTitle: String?
    var artists: [ArtistEntity]
    var album: AlbumEntity?
    var composers: [ArtistEntity]
    var internationalStandardRecordingCode: String?
    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(title)", subtitle: artistName.isEmpty ? "Song" : "Song by \(artistName)", image: shown(Int(VOICE_SONG), id, known(albumTitle ?? "").map { "\($0)\t\(artistName)" })) }
    init(_ f: Found) {
        id = f.id; title = f.title; artistName = f.artist; albumTitle = f.album.isEmpty ? nil : f.album
        artists = f.artist.isEmpty ? [] : [ArtistEntity(named: f.artist)]
        album = f.album.isEmpty ? nil : AlbumEntity(Found(kind: Int32(VOICE_ALBUM), id: f.album, title: f.album, artist: f.artist, album: ""))
        composers = []
    }

    struct SongQuery: EntityStringQuery {
        func entities(for ids: [String]) async throws -> [SongEntity] { await items(Int(VOICE_SONG), ids).map(SongEntity.init) }
        func entities(matching words: String) async throws -> [SongEntity] { await find(words, Int(VOICE_SONG)).map(SongEntity.init) }
    }
}

@available(iOS 27.0, macOS 27.0, *)
@UnionValue
enum TapeOwner {
    case person(IntentPerson)
    case name(String)
}

@available(iOS 27.0, macOS 27.0, *)
extension TapeOwner {
    static var typeDisplayRepresentation: TypeDisplayRepresentation { "Owner" }
    static let caseDisplayRepresentations: [Cases: DisplayRepresentation] = [.person: "Person", .name: "Name"]
}

/// A tape: what Siri calls a playlist.
@available(iOS 27.0, macOS 27.0, *)
@AppEntity(schema: .audio.playlist)
struct TapeEntity {
    static let defaultQuery = TapeQuery()
    let id: String
    var title: String
    var owner: TapeOwner?
    var createdByMe: Bool?
    var curatedForMe: Bool?
    // our word for it, for Siri: "play the tape ..."
    static var typeDisplayRepresentation: TypeDisplayRepresentation { TypeDisplayRepresentation(name: "Tape", synonyms: ["Mixtape", "Cassette", "Playlist"]) }
    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(title)", subtitle: genre ? "Genre" : "Tape", image: picture(Int(VOICE_TAPE)), synonyms: ["\(title) tape", "the tape \(title)"]) }
    init(_ f: Found) { id = f.id; title = f.title; createdByMe = true; genre = f.artist == "Genre" }
    var genre = false
    init(new name: String) { id = VOICE_NEW + name; title = name; createdByMe = true; genre = false }

    struct TapeQuery: EntityStringQuery {
        func entities(for ids: [String]) async throws -> [TapeEntity] {
            let fresh = ids.filter { $0.hasPrefix(VOICE_NEW) }.map { TapeEntity(new: String($0.dropFirst(VOICE_NEW.count))) }
            return await items(Int(VOICE_TAPE), ids.filter { !$0.hasPrefix(VOICE_NEW) }).map(TapeEntity.init) + fresh
        }
        // No tape of that name: one that isn't there yet, for "add this to the tape Summer", which makes it. Played, it says that there is none
        func entities(matching words: String) async throws -> [TapeEntity] {
            let found = await find(words, Int(VOICE_TAPE)).map(TapeEntity.init)
            let name = words.trimmingCharacters(in: .whitespaces)
            return found.isEmpty && !name.isEmpty ? [TapeEntity(new: name)] : found
        }
    }
}

#if !TD_STORE
/// A saved radio station.
@available(iOS 27.0, macOS 27.0, *)
@AppEntity(schema: .audio.liveRadioStation)
struct StationEntity {
    // the kind of thing, for Siri and for the phone's search, which lists each kind under a heading of its own
    static var typeDisplayRepresentation: TypeDisplayRepresentation { TypeDisplayRepresentation(name: "Radio Station", numericFormat: "\(placeholder: .int) radio stations") }
    static let defaultQuery = StationQuery()
    let id: String
    var title: String
    var providerName: String?
    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(title)", subtitle: "Radio station", image: picture(Int(VOICE_STATION))) }
    init(_ f: Found) { id = f.id; title = f.title }

    struct StationQuery: EntityStringQuery {
        func entities(for ids: [String]) async throws -> [StationEntity] { await items(Int(VOICE_STATION), ids).map(StationEntity.init) }
        func entities(matching words: String) async throws -> [StationEntity] { await find(words, Int(VOICE_STATION)).map(StationEntity.init) }
    }
}
#endif

#if TD_STORE
@available(iOS 27.0, macOS 27.0, *)
@UnionValue
enum AudioItem {
    case song(SongEntity)
    case album(AlbumEntity)
    case artist(ArtistEntity)
    case playlist(TapeEntity)
}
#else
@available(iOS 27.0, macOS 27.0, *)
@UnionValue
enum AudioItem {
    case song(SongEntity)
    case album(AlbumEntity)
    case artist(ArtistEntity)
    case playlist(TapeEntity)
    case liveRadioStation(StationEntity)
}
#endif

@available(iOS 27.0, macOS 27.0, *)
extension AudioItem {
    static var typeDisplayRepresentation: TypeDisplayRepresentation { "Music" }
#if TD_STORE
    static let caseDisplayRepresentations: [Cases: DisplayRepresentation] = [.song: "Song", .album: "Album", .artist: "Artist", .playlist: "Tape"]
#else
    static let caseDisplayRepresentations: [Cases: DisplayRepresentation] = [.song: "Song", .album: "Album", .artist: "Artist", .playlist: "Tape", .liveRadioStation: "Radio Station"]
#endif
    init?(_ f: Found) {
        switch f.kind {
        case Int32(VOICE_ARTIST): self = .artist(ArtistEntity(f))
        case Int32(VOICE_ALBUM): self = .album(AlbumEntity(f))
        case Int32(VOICE_SONG): self = .song(SongEntity(f))
        case Int32(VOICE_TAPE): self = .playlist(TapeEntity(f))
#if !TD_STORE
        case Int32(VOICE_STATION): self = .liveRadioStation(StationEntity(f))
#endif
        default: return nil
        }
    }
}

private let anything: Set<String> = ["something", "anything", "music", "some music", "my music", "songs", "some songs", "my songs", "something good", "something else",
                                     "whatever", "random", "random music", "random songs", "a song", "tape deck", "my favorites", "favorites", "my favourites", "favourites"]
@available(iOS 27.0, macOS 27.0, *)
private var mostPlayed: AudioItem { .playlist(TapeEntity(Found(kind: Int32(VOICE_TAPE), id: VOICE_DECK, title: "Most played", artist: "", album: ""))) }

/// What Siri asks when somebody names music: the words, and what the library has with them.
@available(iOS 27.0, macOS 27.0, *)
struct AudioItemQuery: IntentValueQuery {
    func values(for input: AudioSearch) async throws -> [AudioItem] {
        switch input.criteria {
        case .searchQuery(let words):
            ios_voice_said("Siri asks for music by words")
            // "play something", "play some music": Siri passes that on as words to look for. It names nothing: the songs played most
            let said = words.lowercased().trimmingCharacters(in: .whitespacesAndNewlines.union(.punctuationCharacters))
            if anything.contains(said) { return [mostPlayed] }
            let all = await find(words).compactMap(AudioItem.init)
            // said in words: with nothing at all Siri asks again and again, and then only says that there was a problem
            if all.isEmpty { throw NotPlaying(why: "I can't find \(words) in Tape Deck.") }
            return all
        case .unspecified:                      // "play something": nothing is named: what is in the deck, as its PLAY key has it
            ios_voice_said("Siri asks for music, whichever")
            return [mostPlayed]
        default:
            ios_voice_said("Siri asks for music by something else than words")
            return []
        }
    }
}

@available(iOS 27.0, macOS 27.0, *)
@AppEnum(schema: .audio.playbackAttributes)
enum PlaybackAttributes: String {
    case shuffle
    case `repeat`
    static let caseDisplayRepresentations: [Self: DisplayRepresentation] = [.shuffle: "Shuffle", .`repeat`: "Repeat"]
}

@available(iOS 27.0, macOS 27.0, *)
@AppEnum(schema: .audio.queueInsertionLocation)
enum QueueInsertionLocation: String {
    case next
    case tail
    static let caseDisplayRepresentations: [Self: DisplayRepresentation] = [.next: "Play Next", .tail: "Play Last"]
}

/// The schema has a place for a tape that was made ready before it plays. Tape Deck makes none ready, so there never is one.
@available(iOS 27.0, macOS 27.0, *)
@AppEntity(schema: .audio.warmupAudioQueueResult)
struct WarmupAudioQueueResult {
    static let defaultQuery = WarmupQuery()
    let id: String
    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "Tape Deck") }

    struct WarmupQuery: EntityStringQuery {
        func entities(for ids: [String]) async throws -> [WarmupAudioQueueResult] { [] }
        func entities(matching words: String) async throws -> [WarmupAudioQueueResult] { [] }
    }
}

@available(iOS 27.0, macOS 27.0, *)
@AppIntent(schema: .audio.playAudio)
struct PlayAudioIntent: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Play Audio"
#if TD_STORE
    static let description = IntentDescription("Plays an artist, an album, a tape or a song from your Tape Deck library.")
#else
    static let description = IntentDescription("Plays an artist, an album, a tape or a song from your Tape Deck library, or a saved radio station.")
#endif
    var audioEntity: AudioItem
    @Parameter(default: []) var playbackAttributes: Set<PlaybackAttributes>
    var warmupAudioQueueResult: WarmupAudioQueueResult?
    var queueLocation: QueueInsertionLocation?

    func perform() async throws -> some IntentResult {
        ios_voice_said("Siri says play")
        let (kind, id): (Int32, String) = switch audioEntity {
        case .artist(let a): (Int32(VOICE_ARTIST), a.id)
        case .album(let a): (Int32(VOICE_ALBUM), a.id)
        case .song(let s): (Int32(VOICE_SONG), s.id)
        case .playlist(let t): (Int32(VOICE_TAPE), t.id)
#if !TD_STORE
        case .liveRadioStation(let r): (Int32(VOICE_STATION), r.id)
#endif
        }
        // "next", "later": one more on the mix, which goes on after what plays
        try await playItem(kind, id, shuffle: playbackAttributes.contains(.shuffle), add: queueLocation != nil)
        return .result()
    }
}

/// "Add this song to the tape Summer": to its end. A tape of that name is made if there is none (see TapeQuery).
@available(iOS 27.0, macOS 27.0, *)
@AppIntent(schema: .audio.addToPlaylist)
struct AddToTapeIntent: AppIntent {
    static let title: LocalizedStringResource = "Add to Tape"
    static let description = IntentDescription("Adds a song, an album or an artist's songs to a tape. A tape of that name is made if there is none.")
    var audioEntity: AudioItem
    var playlist: TapeEntity

    func perform() async throws -> some IntentResult & ProvidesDialog {
        let (kind, id): (Int32, String) = switch audioEntity {
        case .artist(let a): (Int32(VOICE_ARTIST), a.id)
        case .album(let a): (Int32(VOICE_ALBUM), a.id)
        case .song(let s): (Int32(VOICE_SONG), s.id)
        case .playlist(let t): (Int32(VOICE_TAPE), t.id)
#if !TD_STORE
        case .liveRadioStation(let r): (Int32(VOICE_STATION), r.id)
#endif
        }
        let tape = playlist.id
        let (ok, said): (Bool, String) = await withCheckedContinuation { done in
            DispatchQueue.global(qos: .userInitiated).async {
                var text = [CChar](repeating: 0, count: 300)
                let ok = ios_tape_add(kind, id, tape, &text, text.count)
                done.resume(returning: (ok, String(cString: text)))
            }
        }
        if !ok { throw NotPlaying(why: said) }
        return .result(dialog: "\(said)")
    }
}

private func playItem(_ kind: Int32, _ id: String, shuffle: Bool = false, add: Bool = false) async throws {
    let why: String? = await withCheckedContinuation { done in
        DispatchQueue.global(qos: .userInitiated).async {
            var text = [CChar](repeating: 0, count: 300)
            let ok = add ? ios_add_item(kind, id, &text, text.count) : ios_play_item(kind, id, shuffle, &text, text.count)
            done.resume(returning: ok ? nil : String(cString: text))
        }
    }
    if let why { throw NotPlaying(why: why) }
}

// ---- A result of the phone's search that is tapped: Tape Deck opens, and it plays ----
@available(iOS 27.0, macOS 27.0, *)
struct OpenArtist: OpenIntent {
    static let title: LocalizedStringResource = "Play Artist"
    @Parameter(title: "Artist") var target: ArtistEntity
    func perform() async throws -> some IntentResult { ios_voice_said("a found artist is opened"); try await playItem(Int32(VOICE_ARTIST), target.id); return .result() }
}
@available(iOS 27.0, macOS 27.0, *)
struct OpenAlbum: OpenIntent {
    static let title: LocalizedStringResource = "Play Album"
    @Parameter(title: "Album") var target: AlbumEntity
    func perform() async throws -> some IntentResult { ios_voice_said("a found album is opened"); try await playItem(Int32(VOICE_ALBUM), target.id); return .result() }
}
@available(iOS 27.0, macOS 27.0, *)
struct OpenSong: OpenIntent {
    static let title: LocalizedStringResource = "Play Song"
    @Parameter(title: "Song") var target: SongEntity
    func perform() async throws -> some IntentResult { ios_voice_said("a found song is opened"); try await playItem(Int32(VOICE_SONG), target.id); return .result() }
}
@available(iOS 27.0, macOS 27.0, *)
struct OpenTape: OpenIntent {
    static let title: LocalizedStringResource = "Play Tape"
    @Parameter(title: "Tape") var target: TapeEntity
    func perform() async throws -> some IntentResult { ios_voice_said("a found tape is opened"); try await playItem(Int32(VOICE_TAPE), target.id); return .result() }
}
#if !TD_STORE
@available(iOS 27.0, macOS 27.0, *)
struct OpenStation: OpenIntent {
    static let title: LocalizedStringResource = "Play Radio Station"
    @Parameter(title: "Radio Station") var target: StationEntity
    func perform() async throws -> some IntentResult { ios_voice_said("a found station is opened"); try await playItem(Int32(VOICE_STATION), target.id); return .result() }
}
#endif

// ---- The phone's own index: Siri looks there first for what an app has. Artists, albums and tapes; songs are found by asking ----
@available(iOS 27.0, macOS 27.0, *) extension ArtistEntity: IndexedEntity {}
@available(iOS 27.0, macOS 27.0, *) extension AlbumEntity: IndexedEntity {
    var attributeSet: CSSearchableItemAttributeSet {
        let a = defaultAttributeSet
        a.title = title
        if let by = known(artistName) { a.artist = by; a.keywords = [by]; a.textContent = "\(title) \(by)" }
        // an album's row showed neither its picture nor a second line from what a song's row shows them from: given in every way there is
        a.contentDescription = known(artistName).map { "Album by \($0)" } ?? "Album"
        a.thumbnailData = cover(Int(VOICE_ALBUM), id, album: "\(title)\t\(artistName)") ?? pictures.withLock { $0[Int(VOICE_ALBUM)] }
        return a
    }
}
/// nil: the library's word for a tag that isn't there, which is nothing to find a song by
private func known(_ s: String) -> String? { s.isEmpty || s.hasPrefix("Unknown ") ? nil : s }
@available(iOS 27.0, macOS 27.0, *) extension TapeEntity: IndexedEntity {}
// A song is found by its artist and its album too, an album by its artist: the phone's search looks in these, not in what is shown below the name
@available(iOS 27.0, macOS 27.0, *) extension SongEntity: IndexedEntity {
    var attributeSet: CSSearchableItemAttributeSet {
        let a = defaultAttributeSet
        let by = known(artistName), on = known(albumTitle ?? "")
        a.title = title
        a.artist = by
        a.album = on
        a.keywords = [by, on].compactMap { $0 }
        // the text that is searched in full: an artist's name finds the artist's songs. Nothing more to show: the search lists every field it is given
        a.textContent = ([title, by, on].compactMap { $0 }).joined(separator: " ")
        a.thumbnailData = cover(Int(VOICE_SONG), id, album: known(albumTitle ?? "").map { "\($0)\t\(artistName)" }) ?? pictures.withLock { $0[Int(VOICE_SONG)] }
        return a
    }
}
#if !TD_STORE
@available(iOS 27.0, macOS 27.0, *) extension StationEntity: IndexedEntity {}
#endif

@available(iOS 27.0, macOS 27.0, *)
private func index(_ kind: Int32) async -> Int {
    let text: String? = await withCheckedContinuation { done in
        DispatchQueue.global(qos: .utility).async {
            guard let l = ios_list(kind) else { done.resume(returning: nil); return }
            done.resume(returning: String(cString: l))
            free(l)
        }
    }
    guard let text else { return -1 }
    let key = "voice.index.16.\(kind)"           // 3: songs and albums are found by their artist, too
    var sum: UInt64 = 14695981039346656037                  // FNV-1a: the same from one start to the next, which hashValue isn't
    for b in text.utf8 { sum = (sum ^ UInt64(b)) &* 1099511628211 }
    let mark = String(sum)
    if UserDefaults.standard.string(forKey: key) == mark { return 0 }
    let all = found(Array(text.utf8CString))
    let index = CSSearchableIndex.default()
    // How far it got with this very list is kept: the app is closed or the phone locked long before thousands of songs are written, and
    // then it goes on from there, not from the start
    let part = key + ".part", d = UserDefaults.standard
    var from = 0
    if let p = d.string(forKey: part)?.split(separator: ":"), p.count == 2, String(p[0]) == mark, let n = Int(p[1]) { from = min(n, all.count) }
#if canImport(UIKit)
    // On the iPhone as plain entries of the search, not as Siri's kinds of thing: those it lists each kind under a heading of its own,
    // and draws an album without its picture. These are one list, with the covers. A tap comes to the app (ios_voice_opened)
    do {
        if from == 0 { try await index.deleteSearchableItems(withDomainIdentifiers: ["kind\(kind)"]) }
        while from < all.count {
            let some = all[from..<min(from + 200, all.count)]
            try await index.indexSearchableItems(some.map { plain($0) })
            from += some.count
            d.set("\(mark):\(from)", forKey: part)
        }
    } catch { ios_voice_said("the index refused: \(error.localizedDescription)"); return -1 }
#else
    do {
        if from == 0, d.string(forKey: key) != nil {        // another list was written before: what has gone since goes from the index
            switch kind {
            case Int32(VOICE_ARTIST): try await index.deleteAppEntities(ofType: ArtistEntity.self)
            case Int32(VOICE_ALBUM): try await index.deleteAppEntities(ofType: AlbumEntity.self)
            case Int32(VOICE_SONG): try await index.deleteAppEntities(ofType: SongEntity.self)
#if !TD_STORE
            case Int32(VOICE_STATION): try await index.deleteAppEntities(ofType: StationEntity.self)
#endif
            default: try await index.deleteAppEntities(ofType: TapeEntity.self)
            }
            d.removeObject(forKey: key)
        }
        while from < all.count {
            let some = all[from..<min(from + 200, all.count)]
            switch kind {
            case Int32(VOICE_ARTIST): try await index.indexAppEntities(some.map(ArtistEntity.init))
            case Int32(VOICE_ALBUM): try await index.indexAppEntities(some.map(AlbumEntity.init))
            case Int32(VOICE_SONG): try await index.indexAppEntities(some.map(SongEntity.init))
#if !TD_STORE
            case Int32(VOICE_STATION): try await index.indexAppEntities(some.map(StationEntity.init))
#endif
            default: try await index.indexAppEntities(some.map(TapeEntity.init))
            }
            from += some.count
            d.set("\(mark):\(from)", forKey: part)
        }
    } catch { ios_voice_said("the index refused: \(error.localizedDescription)"); return -1 }
#endif
    d.removeObject(forKey: part)
    UserDefaults.standard.set(mark, forKey: key)
    return all.count
}

/// Every kind; a kind whose list is as it was is left alone. How many songs the library had before
@available(iOS 27.0, macOS 27.0, *)
private func indexAll() async -> UInt32 {
    let songs = ios_voice_songs()
    // Once: everything this app ever put into the phone's search goes, and is written anew. Entries from before a tap on one had a
    // meaning stayed there, and did nothing when tapped
    let d = UserDefaults.standard
    if d.string(forKey: "voice.index.clean") != "17" {
        let index = CSSearchableIndex.default()
        try? await index.deleteAllSearchableItems()
        try? await index.deleteAppEntities(ofType: ArtistEntity.self)
        try? await index.deleteAppEntities(ofType: AlbumEntity.self)
        try? await index.deleteAppEntities(ofType: SongEntity.self)
        try? await index.deleteAppEntities(ofType: TapeEntity.self)
#if !TD_STORE
        try? await index.deleteAppEntities(ofType: StationEntity.self)
#endif
        for k in 0...4 { d.removeObject(forKey: "voice.index.16.\(k)"); d.removeObject(forKey: "voice.index.16.\(k).part") }
        d.set("17", forKey: "voice.index.clean")
        ios_voice_said("the phone's search is cleared of what was there")
    }
#if TD_STORE
    let kinds = [Int32(VOICE_ARTIST), Int32(VOICE_ALBUM), Int32(VOICE_TAPE), Int32(VOICE_SONG)]
#else
    let kinds = [Int32(VOICE_ARTIST), Int32(VOICE_ALBUM), Int32(VOICE_TAPE), Int32(VOICE_STATION), Int32(VOICE_SONG)]
#endif
    for kind in kinds {
        let t0 = Date()
        let n = await index(kind)
        if n != 0 { ios_voice_said("index of kind \(kind): \(n < 0 ? "failed" : "\(n) written"), \(coverCount.withLock { let c = $0; $0 = 0; return c }) covers read, \(Int(Date().timeIntervalSince(t0) * 1000)) ms") }
    }
#if canImport(UIKit)
    await ask()
#endif
    return songs
}

#if canImport(UIKit)
/// A check of what was written, in the log: the artist with the most albums is searched for as the phone's search does it, and what
/// comes back is counted by kind. Only numbers: no names go into the log
@available(iOS 27.0, *)
private func ask() async {
    let text: String? = await withCheckedContinuation { done in
        DispatchQueue.global(qos: .utility).async {
            guard let l = ios_list(Int32(VOICE_ALBUM)) else { done.resume(returning: nil); return }
            done.resume(returning: String(cString: l))
            free(l)
        }
    }
    guard let text else { return }
    var albums: [String: Int] = [:]
    for f in found(Array(text.utf8CString)) { if let by = known(f.artist) { albums[by, default: 0] += 1 } }
    guard let most = albums.max(by: { $0.value < $1.value }) else { return }
    let context = CSUserQueryContext()
    context.fetchAttributes = ["title"]
    context.maxResultCount = 500
    let q = CSUserQuery(userQueryString: most.key, userQueryContext: context)
    var kinds = [0, 0, 0, 0, 0]
    do {
        for try await r in q.responses {
            if case .item(let i) = r, let k = Int(i.item.uniqueIdentifier.prefix(1)), k < 5 { kinds[k] += 1 }
        }
    } catch { ios_voice_said("the search doesn't answer: \(error.localizedDescription)"); return }
    ios_voice_said("searched for the artist with \(most.value) albums: \(kinds[Int(VOICE_ARTIST)]) artists, \(kinds[Int(VOICE_ALBUM)]) albums, \(kinds[Int(VOICE_SONG)]) songs come back")
}
#endif

// What a found thing looks like in the phone's search and to Siri: a picture of its kind (an artist, an album, a song, a tape, a station)
// in the deck's colours. The search puts the app's icon on its corner by itself. Drawn once; until then, the plain symbol
private let symbols = [Int(VOICE_ARTIST): "person.fill", Int(VOICE_ALBUM): "square.stack.fill", Int(VOICE_SONG): "music.note", Int(VOICE_TAPE): "recordingtape", Int(VOICE_STATION): "radio.fill"]
private let pictures = OSAllocatedUnfairLock(initialState: [Int: Data]())
@available(iOS 27.0, macOS 27.0, *)
private func picture(_ kind: Int) -> DisplayRepresentation.Image {
    if let d = pictures.withLock({ $0[kind] }) { return .init(data: d) }
    return .init(systemName: symbols[kind] ?? "recordingtape")
}
/// The song's or the album's own cover, from its file or its folder, made small for the phone's search. nil: it has none.
/// One album's is read once: its songs have the same (kept by album and artist while a list is written)
private let covers = OSAllocatedUnfairLock(initialState: [String: Data?]())
private let coverCount = OSAllocatedUnfairLock(initialState: 0)
private func cover(_ kind: Int, _ id: String, album: String?) -> Data? {
    if let album, let had = covers.withLock({ $0[album] }) { return had }
    var img: UnsafeMutablePointer<UInt8>? = nil
    var len = 0
    var small: Data? = nil
    if ios_voice_cover(Int32(kind), id, &img, &len), let img {
        let file = Data(bytesNoCopy: img, count: len, deallocator: .free)
        if let from = CGImageSourceCreateWithData(file as CFData, nil),
           let t = CGImageSourceCreateThumbnailAtIndex(from, 0, [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: 240, kCGImageSourceCreateThumbnailWithTransform: true] as CFDictionary) {
            let out = NSMutableData()
            if let to = CGImageDestinationCreateWithData(out, UTType.jpeg.identifier as CFString, 1, nil) {
                CGImageDestinationAddImage(to, t, [kCGImageDestinationLossyCompressionQuality: 0.8] as CFDictionary)
                if CGImageDestinationFinalize(to) { small = out as Data }
            }
        }
    }
    let made = small
    if let album { covers.withLock { if $0.count > 4000 { $0.removeAll() }; $0[album] = made } }
    if made != nil { coverCount.withLock { $0 += 1 } }
    return made
}
/// What iOS draws for an album or a song when it shows one: in a suggestion, in Shortcuts, when Siri asks which was meant. Its
/// cover, read when iOS asks for the picture and not before; the tile of its kind if it has none
@available(iOS 27.0, macOS 27.0, *)
private func shown(_ kind: Int, _ id: String, _ album: String?) -> DisplayRepresentation.Image {
    if let d = cover(kind, id, album: album) { return .init(data: d) }
    return picture(kind)
}
private func pictureFile(_ kind: Int) -> URL? {
    FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first?.appendingPathComponent("found-\(kind).png")
}
private struct Tile: View {
    let symbol: String
    var body: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 40, style: .continuous).fill(LinearGradient(colors: [Color(red: 0.24, green: 0.22, blue: 0.20), Color(red: 0.10, green: 0.09, blue: 0.08)], startPoint: .top, endPoint: .bottom))
            Image(systemName: symbol).resizable().scaledToFit().foregroundStyle(Color(red: 1.0, green: 0.70, blue: 0.20)).padding(42).frame(width: 180, height: 180)
        }.frame(width: 180, height: 180)
    }
}
@MainActor private func drawPictures() {
    for (kind, symbol) in symbols {
        let r = ImageRenderer(content: Tile(symbol: symbol))
        r.scale = 2
#if canImport(UIKit)
        let d = r.uiImage?.pngData()
#else
        let d = r.cgImage.flatMap { NSBitmapImageRep(cgImage: $0).representation(using: .png, properties: [:]) }
#endif
        if let d { pictures.withLock { $0[kind] = d }; if let f = pictureFile(kind) { try? d.write(to: f) } }
    }
}

/// One entry of the phone's search: what it is called, whose it is, and its cover, or the picture of its kind
private func plain(_ f: Found) -> CSSearchableItem {
    let a = CSSearchableItemAttributeSet(contentType: .audio)
    let by = known(f.artist), on = known(f.album), kind = Int(f.kind)
    a.title = f.title
    a.displayName = f.title
    switch kind {
    case Int(VOICE_ARTIST): a.contentDescription = "Artist"
    // What it is, in a word; whose it is, as the fields the search has for that. It prints them below, and, which a line of my own
    // with the names in it didn't do, finds a song or an album by its artist's name through them
    case Int(VOICE_ALBUM): a.artist = by; a.contentDescription = "Album"
    case Int(VOICE_SONG): a.artist = by; a.album = on; a.contentDescription = "Song"
    case Int(VOICE_STATION): a.contentDescription = "Radio station"
    default: a.contentDescription = f.artist == "Genre" ? "Genre" : "Tape"
    }
    a.keywords = [by, on].compactMap { $0 }
    a.textContent = ([f.title, by, on].compactMap { $0 }).joined(separator: " ")
    // among Tape Deck's own: the artist of a name before the albums, those before the songs that only have the word in them
    // those that were played stand higher: iosVoiceUsed
    a.rankingHint = NSNumber(value: kind == Int(VOICE_ARTIST) ? 80 : kind == Int(VOICE_ALBUM) || kind == Int(VOICE_TAPE) ? 60 : kind == Int(VOICE_STATION) ? 50 : 30)
    a.userOwned = true                                  // the user's own music, not something an app pushes at them
    let own = kind == Int(VOICE_SONG) ? cover(kind, f.id, album: on.map { "\($0)\t\(f.artist)" })
            : kind == Int(VOICE_ALBUM) ? cover(kind, f.id, album: "\(f.title)\t\(f.artist)") : nil
    a.thumbnailData = own ?? pictures.withLock { $0[kind] }
    return CSSearchableItem(uniqueIdentifier: "\(f.kind):\(f.id)", domainIdentifier: "kind\(f.kind)", attributeSet: a)
}

/// An album, a station or a song began to play, by whatever way (ios/voice.m): iOS is told, as if Siri had been asked for it. From
/// what it is told often, at which times and places, it makes its suggestions: on the lock screen, in the search, in Shortcuts
@_cdecl("ios_voice_donate")
public func iosVoiceDonate(_ kind: Int32, _ what: UnsafePointer<CChar>) {
    guard #available(iOS 27.0, macOS 27.0, *) else { return }
    let id = String(cString: what)
    Task.detached(priority: .utility) {
        guard let f = await items(Int(kind), [id]).first else { return }
        let play = PlayAudioIntent()
        switch Int(kind) {
        case Int(VOICE_ALBUM): play.audioEntity = .album(AlbumEntity(f))
#if !TD_STORE
        case Int(VOICE_STATION): play.audioEntity = .liveRadioStation(StationEntity(f))
#endif
        case Int(VOICE_ARTIST): play.audioEntity = .artist(ArtistEntity(f))
        case Int(VOICE_TAPE): play.audioEntity = .playlist(TapeEntity(f))
        default: play.audioEntity = .song(SongEntity(f))
        }
        do { _ = try await IntentDonationManager.shared.donate(intent: play) } catch { ios_voice_said("iOS takes no word of what plays: \(error.localizedDescription)") }
    }
}

/// A song counted as played, or was heard in the room (ios/voice.m). iOS is told twice over: its entries in the phone's search, the
/// song's, its album's and its artist's, get the time of their last use and a higher rank among Tape Deck's own, and the album (the
/// song, if it has none) is handed over as something that was played, for the suggestions
@_cdecl("ios_voice_used")
public func iosVoiceUsed(_ path: UnsafePointer<CChar>) {
    guard #available(iOS 27.0, macOS 27.0, *) else { return }
    let id = String(cString: path)
    Task.detached(priority: .utility) {
        guard let f = await items(Int(VOICE_SONG), [id]).first else { if id.hasSuffix(".scape") { ios_voice_said("a soundscape plays that the library doesn't list") }; return }
        let by = known(f.artist), on = known(f.album)
#if canImport(UIKit)
        var entries: [CSSearchableItem] = []
        for (kind, name, rank) in [(Int(VOICE_SONG), Optional(f.id), 70), (Int(VOICE_ALBUM), on, 90), (Int(VOICE_ARTIST), by, 100)] {
            guard let name else { continue }
            let a = CSSearchableItemAttributeSet(contentType: .audio)
            a.lastUsedDate = Date()
            a.rankingHint = NSNumber(value: rank)
            let i = CSSearchableItem(uniqueIdentifier: "\(kind):\(name)", domainIdentifier: "kind\(kind)", attributeSet: a)
            i.isUpdate = true                           // only these two fields; one that isn't in the index is dropped
            entries.append(i)
        }
        do { try await CSSearchableIndex.default().indexSearchableItems(entries) } catch { ios_voice_said("the phone's search takes no word of a use: \(error.localizedDescription)") }
#endif
        let key = on.map { "1:" + $0 } ?? "2:" + f.id
        // a soundscape has no end: it is told again each time
        if lastDonated.withLock({ let same = $0 == key; $0 = key; return same }) && !id.hasSuffix(".scape") { return }       // an album once while its songs follow one another
        let play = PlayAudioIntent()
        if let on, let album = await items(Int(VOICE_ALBUM), [on]).first { play.audioEntity = .album(AlbumEntity(album)) } else { play.audioEntity = .song(SongEntity(f)) }
        do { _ = try await IntentDonationManager.shared.donate(intent: play); ios_voice_said("iOS is told of a use") } catch { ios_voice_said("iOS takes no word of what plays: \(error.localizedDescription)") }
    }
}
private let lastDonated = OSAllocatedUnfairLock(initialState: "")

/// One of them was tapped (ios/main.m): it plays
@_cdecl("ios_voice_opened")
public func iosVoiceOpened(_ what: UnsafePointer<CChar>) {
    let s = String(cString: what)
    guard #available(iOS 27.0, macOS 27.0, *), let colon = s.firstIndex(of: ":"), let kind = Int32(s[..<colon]) else { return }
    let id = String(s[s.index(after: colon)...])
    ios_voice_said("a found thing of kind \(kind) is opened")
    Task.detached { try? await playItem(kind, id) }
}

@_cdecl("ios_voice_index")
public func iosVoiceIndex() {
    guard #available(iOS 27.0, macOS 27.0, *) else { return }
    Task.detached(priority: .utility) {                     // at once: the list waits until the deck has read its library
        // the screen may go dark before it is done: iOS gives some more time then. What isn't written by then is written at the next start
#if canImport(UIKit)
        let more = await UIApplication.shared.beginBackgroundTask(withName: "index")
#endif
        await drawPictures()
        var songs = await indexAll()
#if canImport(UIKit)
        await UIApplication.shared.endBackgroundTask(more)
#endif
        while true {                                        // songs came or went (an import, another deck's): once that has settled, anew
            try? await Task.sleep(for: .seconds(120))
            let now = ios_voice_songs()
            if now != songs { songs = await indexAll() }
        }
    }
}
