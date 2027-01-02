using System.Buffers.Binary;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

// The short lines that characters say during play. spmSSVVCC.bin (scenario, section, character)
// holds the texts and spSSVVCC.bin the cues that choose one by slot number. The PAL discs have
// fewer texts in another order, so each US slot looks for the same cue or the same English phrase.
internal sealed class CalloutTexts {
    // File name endings of both languages on the PAL disc, and the memory the US game reserves for
    // the table of each character.
    internal sealed record Edition(string English, string Spanish, int Size);
    const int Selections = 6000, CueTable = 16, CueSize = 20;
    static readonly Regex Name = new(
        @"\A(?<room>r[0-9]{3}\.afs/)spm(?<bank>[0-9]{4}(?<character>[0-9]{2}))\.bin\z");
    static readonly Regex CueName = new(@"\Ar[0-9]{3}\.afs/sp[0-9]{6}\.bin\z");
    static readonly Regex NotWords = new("[^a-z0-9]+");

    readonly Edition edition;
    readonly Func<string, byte[]?> us;
    readonly Dictionary<string, Dictionary<int, (TextSlot English, TextSlot Spanish)>> pairs = [];
    readonly Dictionary<string, PhraseBook> books = [];

    internal CalloutTexts(Edition edition, IEnumerable<string> files, Func<string, byte[]?> us,
                          Func<string, byte[]?> pal) {
        this.edition = edition;
        this.us = us;
        foreach (string file in files.Where(IsCallout)) {
            pairs[file] = Pairs(file, pal);
            if (!books.TryGetValue(Character(file), out var book))
                books[Character(file)] = book = new();
            foreach (var (english, spanish) in pairs[file].Values)
                book.Add(english, spanish);
        }
    }

    internal static bool IsCallout(string file) => Name.IsMatch(file);
    internal static bool IsCue(string file) => CueName.IsMatch(file);
    internal static string CueFile(string file) => BankFile(file, "sp", "");
    internal static IEnumerable<string> Sources(Edition edition, string file) =>
        new[] { edition.English, edition.Spanish }.SelectMany(
            language => new[] { BankFile(file, "spm", language), BankFile(file, "sp", language) });

    internal ItemMerge Merge(string file, byte[] data) {
        var slots = TextTables.Read(data);
        var byCue = new Dictionary<int, TextSlot>();
        foreach (var (selection, text) in Cues(us(CueFile(file)) ?? []))
            if (text < slots.Count && pairs[file].TryGetValue(selection, out var pair) &&
                Words(slots[text]) is { Length: > 0 } words && words == Words(pair.English) &&
                TextTables.Spanish(pair.Spanish))
                byCue.TryAdd(text, pair.Spanish);
        var book = books[Character(file)];
        var merge = TextTables.Merge(slots, i => byCue.GetValueOrDefault(i) ?? book.Find(slots[i]));
        return new(merge.Translated == 0 ? data : TextTables.Write(merge.Slots, edition.Size, true),
                   merge.Translated, merge.Untranslated);
    }

    // Each used selection and the slot of its text.
    internal static List<(int Selection, int Text)> Cues(byte[] data) {
        var cues = new List<(int, int)>();
        if (!data.AsSpan().StartsWith("HTGN"u8))
            return cues;
        uint table = data.Length < CueTable + 4 ? uint.MaxValue : U32(data, CueTable);
        if (table + 4L * Selections > data.Length)
            throw new InvalidDataException(
                "A game cue file is damaged or has an unsupported layout.");
        for (int selection = 0; selection < Selections; selection++) {
            uint at = U32(data, (int)table + 4 * selection);
            if (at != 0 && (long)at + CueSize <= data.Length)
                cues.Add((selection,
                          BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan((int)at + 2))));
        }
        return cues;
    }

    Dictionary<int, (TextSlot, TextSlot)> Pairs(string file, Func<string, byte[]?> pal) {
        (List<TextSlot> Slots, List<(int Selection, int Text)> Cues) Read(string language) =>
            (TextTables.Read(pal(BankFile(file, "spm", language)) ?? []),
             Cues(pal(BankFile(file, "sp", language)) ?? []));
        var english = Read(edition.English);
        var spanish = Read(edition.Spanish);
        var translated = spanish.Cues.Where(cue => cue.Text < spanish.Slots.Count)
                             .ToDictionary(cue => cue.Selection, cue => spanish.Slots[cue.Text]);
        return english.Cues
            .Where(cue => cue.Text < english.Slots.Count && translated.ContainsKey(cue.Selection))
            .ToDictionary(cue => cue.Selection,
                          cue => (english.Slots[cue.Text], translated[cue.Selection]));
    }

    static string Character(string file) => Name.Match(file).Groups["character"].Value;
    static string BankFile(string file, string kind, string language) {
        var match = Name.Match(file);
        return match.Groups["room"].Value + kind + match.Groups["bank"].Value + language + ".bin";
    }
    static uint U32(byte[] data, int at) =>
        BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));

    static string Phrase(TextSlot slot) =>
        string.Join(' ', Encoding.UTF8
                             .GetString(Encoding.Latin1.GetBytes(
                                 TextTables.WithoutTags(string.Join(' ', slot.Lines))))
                             .ToLowerInvariant()
                             .Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
    static string Words(TextSlot slot) => NotWords.Replace(Phrase(slot), "");

    // The Spanish lines of each English phrase of a character: with the same punctuation first, and
    // the most frequent ones when there are several.
    sealed class PhraseBook {
        readonly Dictionary<string, Dictionary<string, (TextSlot Slot, int Count)>> exact = [],
                                                                                    words = [];

        internal void Add(TextSlot english, TextSlot spanish) {
            if (Words(english).Length == 0 || !TextTables.Spanish(spanish))
                return;
            Count(exact, Phrase(english), spanish);
            Count(words, Words(english), spanish);
        }
        internal TextSlot? Find(TextSlot english) =>
            (exact.GetValueOrDefault(Phrase(english)) ?? words.GetValueOrDefault(Words(english)))
                ?.OrderByDescending(found => found.Value.Count)
                .ThenBy(found => found.Key, StringComparer.Ordinal)
                .First()
                .Value.Slot;
        static void Count(Dictionary<string, Dictionary<string, (TextSlot Slot, int Count)>> book,
                          string key, TextSlot spanish) {
            if (!book.TryGetValue(key, out var found))
                book[key] = found = [];
            string lines = string.Join('\0', spanish.Lines);
            found[lines] = (spanish, found.GetValueOrDefault(lines).Count + 1);
        }
    }
}
