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
        screen is EEftScreenType.TraderDialog or EEftScreenType.EventDialog;

    internal static RaidContext Read()
    {
        var world = Singleton<GameWorld>.Instantiated ? Singleton<GameWorld>.Instance : null;
        if (!world || world is HideoutGameWorld) return default;
        // Visit Trader creates a real player camera before the dialogue UI opens.
        if (world is NarrateGameWorld)
            return new(null, "Capture disabled during trader visits.");
        if (world!.MainPlayer is not { IsYourPlayer: true } player || !player) return default;

        // Check playback too so pauses between lines don't restart capture.
        // The public Instance getter creates a director if none exists.
        var screen = EftScreenManager._instance?.CurrentScreenController?.ScreenType ?? EEftScreenType.None;
        if (IsCinematicScreen(screen) || SequencePlayer.IsPlaying ||
            InGameCutsceneController._instance?.IsPlaying() == true)
            return new(player, "Capture paused for dialogue or a cutscene.");

        // In build 40743 the dialogue screen owns the subtitle view directly.
        if (MonoBehaviourSingleton<CommonUI>.Instantiated &&
            MonoBehaviourSingleton<CommonUI>.Instance.TraderDialogScreen is { } dialog && dialog &&
            dialog._subtitlesView is { } view && view && view.isActiveAndEnabled)
            return new(player, "Capture paused for subtitles.");
        return new(player, null);
    }
}
