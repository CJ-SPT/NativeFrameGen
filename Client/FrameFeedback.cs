namespace NativeFrameGen;

// The menu pauses capture. Keep the last completed sample for inspection there.
// Count actual submissions, never the selected multiplier or evaluation calls.
internal sealed class FrameFeedback
{
    private float _start = -1;
    private Stats _before;
    private GenerationMode _mode;
    private string? _sample;
    private string _reason = "";

    internal string Message(GenerationMode selected) =>
        selected != _mode ? "" : _sample ?? _reason;

    internal void Wait(GenerationMode mode, string reason, bool paused = false)
    {
        _start = -1;
        if (paused && mode == _mode && _reason.Length != 0) return;
        _sample = null;
        _mode = mode;
        _reason = reason;
    }

    internal void Observe(GenerationMode mode, Stats stats, float now)
    {
        if (_mode != mode || _start < 0 || stats.Originals < _before.Originals ||
            stats.Extras < _before.Extras || now < _start)
        {
            Wait(mode, "Waiting for one second of first-person gameplay.");
            _start = now;
            _before = stats;
            return;
        }
        float seconds = now - _start;
        if (seconds < 1) return;
        int real = stats.Originals - _before.Originals;
        int extra = stats.Extras - _before.Extras;
        int drops = stats.Dropped - _before.Dropped;
        string source = mode.IsIntel() ? "XeSS queued" : "Submitted";
        _sample = $"Last raid sample ({seconds:F1}s). {source} {real} original and {extra} generated frames. " +
                  $"{drops} dropped. Windows may display fewer frames.";
        _start = now;
        _before = stats;
    }
}
