using System;
using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;

namespace SgrtSdk.WpfDemo
{
    /// <summary>A numeric text box and slider that always edit the same value.</summary>
    internal sealed class ParameterControl : Grid
    {
        private readonly TextBox _text;
        private readonly Slider _slider;
        private bool _syncing;

        internal ParameterControl(string label, double minimum, double maximum,
                                 double value, double smallChange = 1, string format = "0.##")
        {
            Format = format;
            ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(150) });
            ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(86) });
            Margin = new Thickness(0, 3, 0, 3);

            var name = new TextBlock
            {
                Text = label,
                VerticalAlignment = VerticalAlignment.Center,
                Foreground = UiTheme.TextSecondary,
                TextTrimming = TextTrimming.CharacterEllipsis
            };
            SetColumn(name, 0);
            Children.Add(name);

            _text = new TextBox
            {
                Style = UiTheme.TextBoxStyle,
                TextAlignment = TextAlignment.Right,
                VerticalContentAlignment = VerticalAlignment.Center,
                MinWidth = 70
            };
            AutomationProperties.SetName(_text, label + " 数值");

            _slider = new Slider
            {
                Style = UiTheme.SliderStyle,
                Minimum = minimum,
                Maximum = maximum,
                SmallChange = smallChange,
                LargeChange = smallChange * 10,
                TickFrequency = smallChange,
                IsSnapToTickEnabled = false,
                VerticalAlignment = VerticalAlignment.Center,
                Value = Math.Max(minimum, Math.Min(maximum, value))
            };
            _slider.ValueChanged += (_, _) =>
            {
                if (_syncing) return;
                _syncing = true;
                _text.Text = _slider.Value.ToString(Format, CultureInfo.InvariantCulture);
                _syncing = false;
            };
            AutomationProperties.SetName(_slider, label);
            SetColumn(_slider, 1);
            Children.Add(_slider);

            _text.Text = _slider.Value.ToString(Format, CultureInfo.InvariantCulture);
            _text.TextChanged += (_, _) =>
            {
                if (_syncing || !_text.IsKeyboardFocusWithin) return;
                if (double.TryParse(_text.Text, NumberStyles.Float, CultureInfo.InvariantCulture,
                                    out double parsed))
                {
                    _syncing = true;
                    _slider.Value = Clamp(parsed);
                    _syncing = false;
                }
            };
            _text.LostKeyboardFocus += (_, _) => CommitText();
            _text.KeyDown += (_, e) =>
            {
                if (e.Key == System.Windows.Input.Key.Enter) CommitText();
            };
            SetColumn(_text, 2);
            Children.Add(_text);
        }

        internal string Format { get; }

        internal double Value
        {
            get => _slider.Value;
            set
            {
                _syncing = true;
                _slider.Value = Clamp(value);
                _text.Text = _slider.Value.ToString(Format, CultureInfo.InvariantCulture);
                _syncing = false;
            }
        }

        internal void SetEnabled(bool enabled)
        {
            _slider.IsEnabled = enabled;
            _text.IsEnabled = enabled;
        }

        private void CommitText()
        {
            if (double.TryParse(_text.Text, NumberStyles.Float, CultureInfo.InvariantCulture,
                                out double parsed))
            {
                Value = parsed;
            }
            else
            {
                Value = _slider.Value;
            }
        }

        private double Clamp(double value) => Math.Max(_slider.Minimum, Math.Min(_slider.Maximum, value));
    }
}
