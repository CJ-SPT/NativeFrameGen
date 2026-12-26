using Comfort.Common;
using Cutscene;
using EFT;
using EFT.AnimationSequencePlayer;
using EFT.UI;
using EFT.UI.Screens;

namespace NativeFrameGen;

// A missing player ends a session. A cinematic inside a raid only pauses it.
internal readonly record struct RaidContext(Player? Player, string? Reason)
{
    internal bool CanRender => Player != null && Reason == null;

    internal static bool IsCinematicScreen(EEftScreenType screen) =>
        screen is EEftScreenType.TraderDialog or EEftScreenType.EventDialog
            or EEftScreenType.IntroVideo or EEftScreenType.CutsceneSubtitles;

    internal static RaidContext Read()
    {
        var world = Singleton<GameWorld>.Instantiated ? Singleton<GameWorld>.Instance : null;
        if (!world || world!.TryCast<HideoutGameWorld>() != null) return default;
        // Visit Trader has its own local GameWorld, player and camera. Exclude
        // it from load through teardown, even before the dialogue UI opens.
        if (world.TryCast<NarrateGameWorld>() != null)
            return new(null, "Capture disabled during trader visits.");
        if (world.MainPlayer is not { IsYourPlayer: true } player || !player) return default;

        // The tutorial intro owns a separate subtitle view. Check the screen
        // and playback state so a gap between lines cannot restart capture.
        var screen = EftScreenManager._instance?.CurrentScreenController?.ScreenType ?? EEftScreenType.None;
        if (IsCinematicScreen(screen) || SequencePlayer.IsPlaying ||
            InGameCutsceneController._instance?.IsPlaying() == true ||
            world.CutscenesClientController is { _disposed: false, _playerStateLockedByCutscene: true })
            return new(player, "Capture paused for dialogue or a cutscene.");

        // A subtitle source can keep authority after its last line. Only the
        // visible view should interrupt ordinary gameplay outside those screens.
        var subtitles = ItemUiContext.Instance?.SubtitlesController;
        if (subtitles && subtitles!._isVisible && subtitles.CurrentAuthority != ESubtitlesSource.None &&
            subtitles._subtitlesView is { } view && view && view.isActiveAndEnabled)
            return new(player, "Capture paused for subtitles.");
        return new(player, null);
    }
}
