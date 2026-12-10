using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Markup;
using System.Windows.Media;

namespace SgrtSdk.WpfDemo
{
    /// <summary>ATLAS/Mono-BPS 基线令牌在 WPF 中的唯一映射。</summary>
    internal static class UiTheme
    {
        internal static readonly Brush Bg = Freeze("#f5f6f8");
        internal static readonly Brush Surface = Freeze("#ffffff");
        internal static readonly Brush SurfaceAlt = Freeze("#f8f9fb");
        internal static readonly Brush HeaderBg = Freeze("#f0f2f5");
        internal static readonly Brush InfoBg = Freeze("#eef3fb");
        internal static readonly Brush InfoBorder = Freeze("#c7d6ee");
        internal static readonly Brush Border = Freeze("#d0d4dc");
        internal static readonly Brush Divider = Freeze("#e0e3e8");
        internal static readonly Brush ControlBorder = Freeze("#c0c4cc");
        internal static readonly Brush BorderHover = Freeze("#4a90d9");
        internal static readonly Brush Focus = Freeze("#2b5797");
        internal static readonly Brush Text = Freeze("#2c3e50");
        internal static readonly Brush TextSecondary = Freeze("#4a5568");
        internal static readonly Brush TextMuted = Freeze("#8a8f98");
        internal static readonly Brush TextPlaceholder = Freeze("#b0b0b0");
        internal static readonly Brush LogText = Freeze("#333333");
        internal static readonly Brush Primary = Freeze("#2b5797");
        internal static readonly Brush PrimaryHover = Freeze("#1f4380");
        internal static readonly Brush PrimaryPressed = Freeze("#1d3f6e");
        internal static readonly Brush PrimaryLight = Freeze("#e8f0fe");
        internal static readonly Brush Success = Freeze("#27ae60");
        internal static readonly Brush SuccessHover = Freeze("#167a41");
        internal static readonly Brush SuccessBg = Freeze("#e6f9ed");
        internal static readonly Brush Warning = Freeze("#e67e22");
        internal static readonly Brush WarningBg = Freeze("#fef3e2");
        internal static readonly Brush Danger = Freeze("#c0392b");
        internal static readonly Brush DangerHover = Freeze("#a93226");
        internal static readonly Brush DangerBg = Freeze("#fdf0f0");
        internal static readonly Brush DangerBorder = Freeze("#e8d0d0");
        internal static readonly Brush HoverBg = Freeze("#e8ecf1");
        internal static readonly Brush PressedBg = Freeze("#dde3ea");
        internal static readonly Brush DisabledText = Freeze("#b0b0b0");
        internal static readonly Brush DisabledBg = Freeze("#fafbfc");
        internal static readonly Brush DisabledBorder = Freeze("#e8e8e8");
        internal static readonly Brush CameraBg = Freeze("#1a1a2e");
        internal static readonly Brush CloudBg = Freeze("#0d1b2a");

        internal static readonly FontFamily UiFont = new FontFamily("Segoe UI, Microsoft YaHei, sans-serif");
        internal static readonly FontFamily MonoFont = new FontFamily("Consolas");

        internal static readonly Style ButtonStyle;
        internal static readonly Style PrimaryButtonStyle;
        internal static readonly Style DangerButtonStyle;
        internal static readonly Style DangerOutlineButtonStyle;
        internal static readonly Style TextBoxStyle;
        internal static readonly Style ComboBoxStyle;
        internal static readonly Style CheckBoxStyle;
        internal static readonly Style SliderStyle;
        internal static readonly Style ListBoxStyle;
        internal static readonly Style LogListStyle;
        internal static readonly Style ListBoxItemStyle;
        internal static readonly Style TabControlStyle;
        internal static readonly Style TabItemStyle;
        internal static readonly Style GroupBoxStyle;
        internal static readonly Style ScrollBarStyle;

        static UiTheme()
        {
            ButtonStyle = MakeButtonStyle(Bg, Text, ControlBorder, HoverBg, BorderHover, PressedBg);
            PrimaryButtonStyle = MakeButtonStyle(Primary, Surface, Primary, PrimaryHover, PrimaryHover, PrimaryPressed);
            DangerButtonStyle = MakeButtonStyle(Danger, Surface, Danger, DangerHover, DangerHover, DangerHover);
            DangerOutlineButtonStyle = MakeButtonStyle(Bg, Danger, DangerBorder, DangerBg, Danger, DangerBg);
            TextBoxStyle = MakeTextBoxStyle();
            ComboBoxStyle = MakeInputStyle(typeof(ComboBox));
            CheckBoxStyle = MakeCheckBoxStyle();
            SliderStyle = MakeSliderStyle();
            ListBoxItemStyle = MakeListBoxItemStyle();
            ListBoxStyle = MakeListBoxStyle(false);
            LogListStyle = MakeListBoxStyle(true);
            TabControlStyle = MakeTabControlStyle();
            TabItemStyle = MakeTabItemStyle();
            GroupBoxStyle = MakeGroupBoxStyle();
            ScrollBarStyle = MakeScrollBarStyle();
        }

        private static SolidColorBrush Freeze(string hex)
        {
            var brush = new SolidColorBrush((Color)ColorConverter.ConvertFromString(hex));
            brush.Freeze();
            return brush;
        }

        private static string Hex(Brush brush) => ((SolidColorBrush)brush).Color.ToString();

        private static ControlTemplate ParseTemplate(string xaml) =>
            (ControlTemplate)XamlReader.Parse(xaml);

        private static Style MakeButtonStyle(Brush background, Brush foreground, Brush border,
                                             Brush hoverBackground, Brush hoverBorder, Brush pressedBackground)
        {
            var style = new Style(typeof(Button));
            style.Setters.Add(new Setter(Control.BackgroundProperty, background));
            style.Setters.Add(new Setter(Control.ForegroundProperty, foreground));
            style.Setters.Add(new Setter(Control.BorderBrushProperty, border));
            style.Setters.Add(new Setter(Control.BorderThicknessProperty, new Thickness(1)));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(14, 5, 14, 5)));
            style.Setters.Add(new Setter(FrameworkElement.MinHeightProperty, 26.0));
            style.Setters.Add(new Setter(Control.FontFamilyProperty, UiFont));
            style.Setters.Add(new Setter(Control.FontSizeProperty, 13.0));
            style.Setters.Add(new Setter(Control.HorizontalContentAlignmentProperty, HorizontalAlignment.Center));
            style.Setters.Add(new Setter(Control.VerticalContentAlignmentProperty, VerticalAlignment.Center));
            style.Setters.Add(new Setter(Control.TemplateProperty, ParseTemplate($@"
<ControlTemplate TargetType='Button' xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml'>
  <Border x:Name='root' Background='{{TemplateBinding Background}}'
          BorderBrush='{{TemplateBinding BorderBrush}}' BorderThickness='{{TemplateBinding BorderThickness}}'
          CornerRadius='5' Padding='{{TemplateBinding Padding}}'>
    <ContentPresenter HorizontalAlignment='Center' VerticalAlignment='Center' RecognizesAccessKey='True'/>
  </Border>
  <ControlTemplate.Triggers>
    <Trigger Property='IsMouseOver' Value='True'>
      <Setter TargetName='root' Property='Background' Value='{Hex(hoverBackground)}'/>
      <Setter TargetName='root' Property='BorderBrush' Value='{Hex(hoverBorder)}'/>
    </Trigger>
    <Trigger Property='IsPressed' Value='True'>
      <Setter TargetName='root' Property='Background' Value='{Hex(pressedBackground)}'/>
      <Setter TargetName='root' Property='BorderBrush' Value='{Hex(hoverBorder)}'/>
    </Trigger>
    <Trigger Property='IsEnabled' Value='False'>
      <Setter TargetName='root' Property='Background' Value='{Hex(DisabledBg)}'/>
      <Setter TargetName='root' Property='BorderBrush' Value='{Hex(DisabledBorder)}'/>
      <Setter Property='Foreground' Value='{Hex(DisabledText)}'/>
    </Trigger>
  </ControlTemplate.Triggers>
</ControlTemplate>")));
            return style;
        }

        private static Style MakeTextBoxStyle()
        {
            var style = MakeInputStyle(typeof(TextBox));
            style.Setters.Add(new Setter(TextBoxBase.CaretBrushProperty, Text));
            style.Setters.Add(new Setter(Control.TemplateProperty, ParseTemplate($@"
<ControlTemplate TargetType='TextBox' xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml'>
  <Border x:Name='root' Background='{{TemplateBinding Background}}'
          BorderBrush='{{TemplateBinding BorderBrush}}' BorderThickness='{{TemplateBinding BorderThickness}}'
          CornerRadius='5' Padding='{{TemplateBinding Padding}}'>
    <ScrollViewer x:Name='PART_ContentHost' Focusable='False'
                  HorizontalScrollBarVisibility='Hidden' VerticalScrollBarVisibility='Hidden'/>
  </Border>
  <ControlTemplate.Triggers>
    <Trigger Property='IsKeyboardFocusWithin' Value='True'>
      <Setter TargetName='root' Property='BorderBrush' Value='{Hex(Focus)}'/>
    </Trigger>
    <Trigger Property='IsMouseOver' Value='True'>
      <Setter TargetName='root' Property='BorderBrush' Value='{Hex(BorderHover)}'/>
    </Trigger>
    <Trigger Property='IsEnabled' Value='False'>
      <Setter TargetName='root' Property='Background' Value='{Hex(DisabledBg)}'/>
      <Setter TargetName='root' Property='BorderBrush' Value='{Hex(DisabledBorder)}'/>
      <Setter Property='Foreground' Value='{Hex(DisabledText)}'/>
    </Trigger>
  </ControlTemplate.Triggers>
</ControlTemplate>")));
            return style;
        }

        private static Style MakeInputStyle(System.Type type)
        {
            var style = new Style(type);
            style.Setters.Add(new Setter(Control.BackgroundProperty, Surface));
            style.Setters.Add(new Setter(Control.ForegroundProperty, Text));
            style.Setters.Add(new Setter(Control.BorderBrushProperty, ControlBorder));
            style.Setters.Add(new Setter(Control.BorderThicknessProperty, new Thickness(1)));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(8, 3, 8, 3)));
            style.Setters.Add(new Setter(FrameworkElement.MinHeightProperty, 26.0));
            style.Setters.Add(new Setter(Control.FontFamilyProperty, UiFont));
            style.Setters.Add(new Setter(Control.FontSizeProperty, 13.0));
            style.Setters.Add(new Setter(Control.VerticalContentAlignmentProperty, VerticalAlignment.Center));
            var disabled = new Trigger { Property = UIElement.IsEnabledProperty, Value = false };
            disabled.Setters.Add(new Setter(Control.BackgroundProperty, DisabledBg));
            disabled.Setters.Add(new Setter(Control.ForegroundProperty, DisabledText));
            disabled.Setters.Add(new Setter(Control.BorderBrushProperty, DisabledBorder));
            style.Triggers.Add(disabled);
            return style;
        }

        private static Style MakeCheckBoxStyle()
        {
            var style = new Style(typeof(CheckBox));
            style.Setters.Add(new Setter(Control.ForegroundProperty, Text));
            style.Setters.Add(new Setter(Control.FontFamilyProperty, UiFont));
            style.Setters.Add(new Setter(Control.FontSizeProperty, 13.0));
            style.Setters.Add(new Setter(Control.VerticalContentAlignmentProperty, VerticalAlignment.Center));
            style.Setters.Add(new Setter(FrameworkElement.MarginProperty, new Thickness(0, 2, 0, 4)));
            return style;
        }

        private static Style MakeSliderStyle()
        {
            var style = new Style(typeof(Slider));
            style.Setters.Add(new Setter(Control.ForegroundProperty, Primary));
            style.Setters.Add(new Setter(Control.BackgroundProperty, Divider));
            style.Setters.Add(new Setter(FrameworkElement.MinHeightProperty, 24.0));
            style.Setters.Add(new Setter(FrameworkElement.MarginProperty, new Thickness(6, 0, 6, 0)));
            style.Setters.Add(new Setter(Control.TemplateProperty, ParseTemplate($@"
<ControlTemplate TargetType='Slider' xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml'>
  <Grid Background='Transparent'>
    <Border Height='4' VerticalAlignment='Center' Background='{{TemplateBinding Background}}' CornerRadius='2'/>
    <Track x:Name='PART_Track' Minimum='{{TemplateBinding Minimum}}' Maximum='{{TemplateBinding Maximum}}'
           Value='{{TemplateBinding Value}}' IsDirectionReversed='False'>
      <Track.DecreaseRepeatButton>
        <RepeatButton Command='Slider.DecreaseLarge' Focusable='False'>
          <RepeatButton.Template>
            <ControlTemplate TargetType='RepeatButton'><Border Background='Transparent'/></ControlTemplate>
          </RepeatButton.Template>
        </RepeatButton>
      </Track.DecreaseRepeatButton>
      <Track.IncreaseRepeatButton>
        <RepeatButton Command='Slider.IncreaseLarge' Focusable='False'>
          <RepeatButton.Template>
            <ControlTemplate TargetType='RepeatButton'><Border Background='Transparent'/></ControlTemplate>
          </RepeatButton.Template>
        </RepeatButton>
      </Track.IncreaseRepeatButton>
      <Track.Thumb>
        <Thumb Width='14' Height='14'>
          <Thumb.Template>
            <ControlTemplate TargetType='Thumb'>
              <Border x:Name='thumb' Background='{Hex(Surface)}' BorderBrush='{Hex(Primary)}'
                      BorderThickness='2' CornerRadius='7'/>
              <ControlTemplate.Triggers>
                <Trigger Property='IsMouseOver' Value='True'>
                  <Setter TargetName='thumb' Property='Background' Value='{Hex(PrimaryLight)}'/>
                  <Setter TargetName='thumb' Property='BorderBrush' Value='{Hex(BorderHover)}'/>
                </Trigger>
                <Trigger Property='IsEnabled' Value='False'>
                  <Setter TargetName='thumb' Property='Background' Value='{Hex(DisabledBg)}'/>
                  <Setter TargetName='thumb' Property='BorderBrush' Value='{Hex(DisabledBorder)}'/>
                </Trigger>
              </ControlTemplate.Triggers>
            </ControlTemplate>
          </Thumb.Template>
        </Thumb>
      </Track.Thumb>
    </Track>
  </Grid>
</ControlTemplate>")));
            return style;
        }

        private static Style MakeListBoxItemStyle()
        {
            var style = new Style(typeof(ListBoxItem));
            style.Setters.Add(new Setter(Control.ForegroundProperty, Text));
            style.Setters.Add(new Setter(Control.BackgroundProperty, Brushes.Transparent));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(6, 3, 6, 3)));
            style.Setters.Add(new Setter(Control.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch));
            var selected = new Trigger { Property = ListBoxItem.IsSelectedProperty, Value = true };
            selected.Setters.Add(new Setter(Control.BackgroundProperty, PrimaryLight));
            selected.Setters.Add(new Setter(Control.ForegroundProperty, Primary));
            style.Triggers.Add(selected);
            var hover = new Trigger { Property = UIElement.IsMouseOverProperty, Value = true };
            hover.Setters.Add(new Setter(Control.BackgroundProperty, HoverBg));
            style.Triggers.Add(hover);
            return style;
        }

        private static Style MakeListBoxStyle(bool log)
        {
            var style = new Style(typeof(ListBox));
            style.Setters.Add(new Setter(Control.BackgroundProperty, Surface));
            style.Setters.Add(new Setter(Control.ForegroundProperty, log ? LogText : Text));
            style.Setters.Add(new Setter(Control.BorderBrushProperty, ControlBorder));
            style.Setters.Add(new Setter(Control.BorderThicknessProperty, new Thickness(1)));
            style.Setters.Add(new Setter(Control.FontFamilyProperty, MonoFont));
            style.Setters.Add(new Setter(Control.FontSizeProperty, log ? 12.0 : 11.0));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(2)));
            style.Setters.Add(new Setter(ScrollViewer.HorizontalScrollBarVisibilityProperty, ScrollBarVisibility.Disabled));
            style.Setters.Add(new Setter(ListBox.ItemContainerStyleProperty, ListBoxItemStyle));
            return style;
        }

        private static Style MakeTabControlStyle()
        {
            var style = new Style(typeof(TabControl));
            style.Setters.Add(new Setter(Control.BackgroundProperty, Surface));
            style.Setters.Add(new Setter(Control.BorderBrushProperty, Border));
            style.Setters.Add(new Setter(Control.BorderThicknessProperty, new Thickness(1)));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(4)));
            return style;
        }

        private static Style MakeTabItemStyle()
        {
            var style = new Style(typeof(TabItem));
            style.Setters.Add(new Setter(Control.FontFamilyProperty, UiFont));
            style.Setters.Add(new Setter(Control.FontSizeProperty, 11.0));
            style.Setters.Add(new Setter(Control.ForegroundProperty, TextMuted));
            style.Setters.Add(new Setter(Control.BackgroundProperty, HeaderBg));
            style.Setters.Add(new Setter(Control.BorderBrushProperty, Border));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(12, 4, 12, 4)));
            var selected = new Trigger { Property = TabItem.IsSelectedProperty, Value = true };
            selected.Setters.Add(new Setter(Control.ForegroundProperty, Primary));
            selected.Setters.Add(new Setter(Control.BackgroundProperty, Surface));
            selected.Setters.Add(new Setter(Control.FontWeightProperty, FontWeights.SemiBold));
            style.Triggers.Add(selected);
            return style;
        }

        private static Style MakeGroupBoxStyle()
        {
            var style = new Style(typeof(GroupBox));
            style.Setters.Add(new Setter(Control.ForegroundProperty, Primary));
            style.Setters.Add(new Setter(Control.BorderBrushProperty, Border));
            style.Setters.Add(new Setter(Control.BackgroundProperty, Surface));
            style.Setters.Add(new Setter(Control.FontFamilyProperty, UiFont));
            style.Setters.Add(new Setter(Control.FontSizeProperty, 13.0));
            style.Setters.Add(new Setter(Control.FontWeightProperty, FontWeights.SemiBold));
            style.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(8, 6, 8, 8)));
            style.Setters.Add(new Setter(FrameworkElement.MarginProperty, new Thickness(0, 0, 0, 8)));
            return style;
        }

        private static Style MakeScrollBarStyle()
        {
            var style = new Style(typeof(ScrollBar));
            style.Setters.Add(new Setter(Control.BackgroundProperty, Brushes.Transparent));
            style.Setters.Add(new Setter(FrameworkElement.WidthProperty, 5.0));
            style.Setters.Add(new Setter(FrameworkElement.MinWidthProperty, 5.0));
            style.Setters.Add(new Setter(Control.TemplateProperty, ParseTemplate($@"
<ControlTemplate TargetType='ScrollBar' xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml'>
  <Grid Background='Transparent'>
    <Track x:Name='PART_Track' Orientation='{{TemplateBinding Orientation}}'
           Minimum='{{TemplateBinding Minimum}}' Maximum='{{TemplateBinding Maximum}}'
           Value='{{TemplateBinding Value}}' ViewportSize='{{TemplateBinding ViewportSize}}'
           IsDirectionReversed='True'>
      <Track.DecreaseRepeatButton>
        <RepeatButton Command='ScrollBar.PageUpCommand' Focusable='False'>
          <RepeatButton.Template>
            <ControlTemplate TargetType='RepeatButton'><Border Background='Transparent'/></ControlTemplate>
          </RepeatButton.Template>
        </RepeatButton>
      </Track.DecreaseRepeatButton>
      <Track.IncreaseRepeatButton>
        <RepeatButton Command='ScrollBar.PageDownCommand' Focusable='False'>
          <RepeatButton.Template>
            <ControlTemplate TargetType='RepeatButton'><Border Background='Transparent'/></ControlTemplate>
          </RepeatButton.Template>
        </RepeatButton>
      </Track.IncreaseRepeatButton>
      <Track.Thumb>
        <Thumb MinHeight='20'>
          <Thumb.Template>
            <ControlTemplate TargetType='Thumb'>
              <Border x:Name='thumb' Background='{Hex(ControlBorder)}' CornerRadius='3'/>
              <ControlTemplate.Triggers>
                <Trigger Property='IsMouseOver' Value='True'>
                  <Setter TargetName='thumb' Property='Background' Value='{Hex(BorderHover)}'/>
                </Trigger>
              </ControlTemplate.Triggers>
            </ControlTemplate>
          </Thumb.Template>
        </Thumb>
      </Track.Thumb>
    </Track>
  </Grid>
  <ControlTemplate.Triggers>
    <Trigger Property='Orientation' Value='Horizontal'>
      <Setter Property='Width' Value='Auto'/>
      <Setter Property='Height' Value='5'/>
      <Setter Property='MinHeight' Value='5'/>
      <Setter TargetName='PART_Track' Property='IsDirectionReversed' Value='False'/>
    </Trigger>
  </ControlTemplate.Triggers>
</ControlTemplate>")));
            return style;
        }
    }
}
