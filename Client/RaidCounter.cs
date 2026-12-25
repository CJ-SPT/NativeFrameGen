using System;
using BepInEx.Logging;
using EFT.UI;
using TMPro;
using UnityEngine;
using UnityEngine.UI;
using Object = UnityEngine.Object;

namespace NativeFrameGen;

// Draw on Tarkov's original FpsLabel. Give its coroutine a separate sink so
// writes after LateUpdate cannot replace the visible line or resize its slot.
internal sealed class RaidCounter(ManualLogSource log) : IDisposable
{
    private TMP_FPSCounter? _panel;
    private TextMeshProUGUI? _display, _sink;
    private GameObject? _copy;
    private LayoutElement? _slot, _box;
    private float _slotMin, _slotWidth, _boxMin, _boxWidth, _reservedBox;
    private float _fontSize, _naturalWidth, _next, _lastSample, _nextWarning;
    private bool _addedSlot, _autoSize;
    private bool _wrap;
    private TextOverflowModes _overflow;
    private TimingStats _timing;

    internal void Refresh(Bridge? bridge, float now, bool debug = false)
    {
        if (now < _next) return;
        try
        {
            _next = now + .25f;
            var panel = PreloaderUI.Instantiated ? PreloaderUI.Instance.FPSCounter : null;
            if (panel == null || !panel.Active)
            {
                Clear();
                return;
            }
            if (panel != _panel || _display == null || _sink == null || panel._fpsCounterLabel != _sink)
            {
                Clear();
                var label = panel._fpsCounterLabel;
                if (label == null || !label.isActiveAndEnabled || panel._layoutElement == null) return;
                Attach(panel, label);
            }
            var sample = bridge?.Timing ?? default;
            if (sample.Seconds > 0 && sample.Originals + sample.Extras > 0)
            {
                _timing = sample;
                _lastSample = now;
            }
            else if (now - _lastSample > 2f) _timing = default;
            Draw(panel, debug);
        }
        catch (Exception ex)
        {
            Clear();
            _next = now + 1;
            if (now < _nextWarning) return;
            _nextWarning = now + 15;
            log.LogWarning($"Retrying fps 1 after a UI change. {ex.Message}");
        }
    }

    internal static float CounterWidth(float naturalWidth, float canvasWidth) =>
        MathF.Min(MathF.Ceiling(naturalWidth + 8), MathF.Floor(canvasWidth * .4f));

    private void Attach(TMP_FPSCounter panel, TextMeshProUGUI label)
    {
        _copy = Object.Instantiate(label.gameObject, label.transform.parent, false);
        _copy.name = "NativeFrameGen.GameFps";
        _sink = _copy.GetComponent<TextMeshProUGUI>();
        (_copy.GetComponent<LayoutElement>() ?? _copy.AddComponent<LayoutElement>()).ignoreLayout = true;
        _sink.maxVisibleCharacters = 0;
        _sink.raycastTarget = false;

        _slot = label.GetComponent<LayoutElement>();
        _addedSlot = _slot == null;
        if (_addedSlot) _slot = label.gameObject.AddComponent<LayoutElement>();
        _slotMin = _slot!.minWidth;
        _slotWidth = _slot.preferredWidth;
        _box = panel._layoutElement;
        _boxMin = _box.minWidth;
        _boxWidth = _box.preferredWidth;
        _reservedBox = -1;
        _fontSize = label.fontSize;
        _autoSize = label.enableAutoSizing;
        _wrap = label.enableWordWrapping;
        _overflow = label.overflowMode;
        _panel = panel;
        _display = label;
        panel._fpsCounterLabel = _sink;
        label.enableAutoSizing = false;
        label.enableWordWrapping = false;
        // Truncate can remove the entire first line on a tight row. Fit to
        // measured bounds before drawing, preserving the native baseline.
        label.overflowMode = TextOverflowModes.Overflow;
        _naturalWidth = label.GetPreferredValues(TimingStats.WidthSample).x;
    }

    private void Draw(TMP_FPSCounter panel, bool debug)
    {
        var label = _display!;
        if (!label.isActiveAndEnabled || label.canvas == null) return;
        float canvasWidth = Screen.width / label.canvas.rootCanvas.scaleFactor;
        float width = CounterWidth(_naturalWidth, canvasWidth);
        if (width <= 8) return;
        var limit = panel._fpsMaxCounterLabel;
        float extra = limit != null && limit.isActiveAndEnabled ? limit.rectTransform.rect.width : 0;
        float total = MathF.Ceiling(width + 10 + extra); // five units of padding on either side
        if (_slot!.minWidth != width) _slot.minWidth = width;
        if (_slot.preferredWidth != width) _slot.preferredWidth = width;
        if (_box!.minWidth != _reservedBox) _boxMin = _box.minWidth;
        if (_box.preferredWidth != _reservedBox) _boxWidth = _box.preferredWidth;
        total = MathF.Max(total, MathF.Max(_boxWidth, _boxMin));
        if (_box.minWidth != total) _box.minWidth = total;
        if (_box.preferredWidth != total) _box.preferredWidth = total;
        if (debug && _reservedBox != total)
            log.LogInfo($"fps 1 reserved {width:F0} units for text in a {total:F0} unit panel.");
        _reservedBox = total;

        string text = _timing.Seconds > 0 ? _timing.CounterText(width < .80f * _naturalWidth)
                                          : "-- FPS (-- base) | Waiting";
        // Measure on the untouched copy at the original font size so a
        // previously shrunk line can return to normal on the next resize.
        float needed = _sink!.GetPreferredValues(text).x;
        float size = _fontSize * MathF.Min(1, (width - 6) / MathF.Max(1, needed));
        // The 4.1 counter coroutine updates its color alongside the base rate.
        if (label.color != _sink.color) label.color = _sink.color;
        if (label.fontSize != size) label.fontSize = size;
        if (label.text != text) label.text = text;
    }

    public void Dispose() => Clear();

    internal void Clear()
    {
        try
        {
            if (_panel != null && _panel._fpsCounterLabel == _sink && _display != null)
            {
                _panel._fpsCounterLabel = _display;
                if (_sink != null)
                {
                    _display.text = _sink.text;
                    _display.color = _sink.color;
                }
            }
            if (_display != null)
            {
                _display.enableWordWrapping = _wrap;
                _display.overflowMode = _overflow;
                _display.fontSize = _fontSize;
                _display.enableAutoSizing = _autoSize;
            }
            if (_slot != null)
            {
                _slot.minWidth = _slotMin;
                _slot.preferredWidth = _slotWidth;
                if (_addedSlot) Object.Destroy(_slot);
            }
            if (_box != null)
            {
                if (_box.minWidth == _reservedBox) _box.minWidth = _boxMin;
                if (_box.preferredWidth == _reservedBox) _box.preferredWidth = _boxWidth;
            }
        }
        catch (Exception ex) { log.LogWarning($"Could not restore fps 1. {ex.Message}"); }
        if (_copy != null)
        {
            _copy.SetActive(false);
            Object.Destroy(_copy);
        }
        _panel = null;
        _display = _sink = null;
        _slot = _box = null;
        _copy = null;
        _timing = default;
    }
}
