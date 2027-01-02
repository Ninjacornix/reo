namespace Outbreak.Launcher.Desktop;

// Language of the game itself, per game. The launcher's own language is in Launcher settings.
public partial class MainWindow {
    bool refreshingGameLanguage;
    void RefreshGameLanguageUi() {
        bool ready = DiscImport.Ready(settings), spanish = settings.GameLanguage() == "es",
             solo = settings.PlayedGameLanguage() == settings.GameLanguage();
        refreshingGameLanguage = true;
        GameLanguagePicker.SelectedValue = settings.GameLanguage();
        refreshingGameLanguage = false;
        GameLanguagePicker.IsEnabled = ready && !updating && !updateRestarting && !game.Running &&
                                       !launching && !backingUp && importCancellation == null;
        GameLanguageHint.Text =
            !ready ? "Set up the game first."
            : !spanish
                ? "Spanish is read once from your own PAL disc image. The US game stays the one that runs."
            : solo
                ? (settings.Game.Id == "file2"
                       ? "Room text, item descriptions, documents, maps, records and part of the character lines, prompts and menus are"
                       : "Room text, scene subtitles, items, documents, maps, records and part of the character lines, prompts and menus are") +
                      " in Spanish. Everything else stays in English."
                : "Co-op runs in English. Spanish is used when you play alone.";
        PlayLanguage.IsVisible = spanish;
        PlayLanguageSummary.Text = solo ? "Spanish" : "English in co-op";
    }
    async void GameLanguageChanged(object? sender, SelectionChangedEventArgs e) {
        if (!initialized || refreshingGameLanguage ||
            GameLanguagePicker.SelectedValue is not string language ||
            language == settings.GameLanguage())
            return;
        await SelectGameLanguage(language, async () => {
            var dialog =
                new OpenFileDialog { Title = "Choose your PAL disc image of " + settings.Game.Name,
                                     Filter = "Disc image (*.iso)|*.iso", CheckFileExists = true };
            return await dialog.ShowDialog(this) == true ? dialog.FileName : null;
        });
    }
    async Task SelectGameLanguage(string language, Func<Task<string?>> chooseDisc) {
        if (updating || updateRestarting || game.Running || launching || backingUp ||
            importCancellation != null || !DiscImport.Ready(settings)) {
            RefreshGameLanguageUi();
            return;
        }
        string id = settings.Game.Id, data = Path.Combine(settings.ImportFolder(), "data");
        SetLaunching(true);
        RefreshGameUi();
        try {
            if (language != "en" && await Task.Run(() => GameLanguages.Find(id)) == null) {
                if (await chooseDisc() is not {} iso) {
                    Status.Text = "Game language unchanged.";
                    return;
                }
                Status.Text = "Reading Spanish text from your PAL disc...";
                await Task.Run(() => GameLanguages.Ensure(data, id, iso));
            }
            settings.SetGameLanguage(language, id);
            settings.Save();
            Status.Text = language == "es"
                              ? settings.Game.Name +
                                    " now plays in Spanish. The PAL disc is no longer needed."
                              : settings.Game.Name + " now plays in English.";
        } catch (Exception error)
            when (error is IOException or InvalidDataException or UnauthorizedAccessException) {
            Status.Text = "Could not change the game language: " + error.Message;
        } finally {
            SetLaunching(false);
            RefreshGameUi();
        }
    }
}
