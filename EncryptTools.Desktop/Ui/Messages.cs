using System;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Layout;

namespace EncryptTools.Desktop.Ui;

internal static class Messages
{
    public static async Task ShowAsync(Window owner, string title, string text)
    {
        var w = new Window
        {
            Title = title,
            Width = 440,
            MinHeight = 120,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            CanResize = false,
        };
        var ok = new Button { Content = "确定", MinWidth = 88, HorizontalAlignment = HorizontalAlignment.Center };
        ok.Click += (_, _) => w.Close();
        w.Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(16),
            Spacing = 14,
            Children =
            {
                new TextBlock { Text = text, TextWrapping = Avalonia.Media.TextWrapping.Wrap },
                ok
            }
        };
        await w.ShowDialog(owner);
    }

    public static async Task<bool> ConfirmAsync(Window owner, string title, string text)
    {
        bool result = false;
        var w = new Window
        {
            Title = title,
            Width = 460,
            MinHeight = 140,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            CanResize = false,
        };
        var yes = new Button { Content = "继续", MinWidth = 88 };
        var no = new Button { Content = "取消", MinWidth = 88 };
        yes.Click += (_, _) => { result = true; w.Close(); };
        no.Click += (_, _) => w.Close();
        w.Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(16),
            Spacing = 14,
            Children =
            {
                new TextBlock { Text = text, TextWrapping = Avalonia.Media.TextWrapping.Wrap },
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    HorizontalAlignment = HorizontalAlignment.Center,
                    Children = { yes, no }
                }
            }
        };
        await w.ShowDialog(owner);
        return result;
    }
}
