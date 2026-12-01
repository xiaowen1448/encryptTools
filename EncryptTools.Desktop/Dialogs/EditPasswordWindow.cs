using System;
using System.IO;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using EncryptTools;
using EncryptTools.Desktop.Ui;
using EncryptTools.PasswordFile;

namespace EncryptTools.Desktop.Dialogs;

public sealed class EditPasswordWindow : Window
{
    public bool Saved { get; private set; }

    public EditPasswordWindow()
    {
        Title = "编辑密码文件";
        Width = 500;
        Height = 420;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;

        var cb = new ComboBox { MinWidth = 300 };
        var txt = new TextBox
        {
            AcceptsReturn = true,
            MinHeight = 120,
            TextWrapping = TextWrapping.Wrap
        };
        var btnDerive = new Button { Content = "系统随机派生", HorizontalAlignment = HorizontalAlignment.Left };
        var lbl = new TextBlock { Opacity = 0.6, TextWrapping = TextWrapping.Wrap };
        string? loadedPath = null;

        PasswordFileService.EnsurePwdDirectory();
        foreach (var file in PasswordFileService.ListPwdFiles())
            cb.Items.Add(Path.GetFileName(file));
        if (cb.Items.Count > 0)
            cb.SelectedIndex = 0;

        void LoadSelected()
        {
            loadedPath = null;
            if (cb.SelectedItem is not string name)
                return;
            var path = Path.Combine(PasswordFileService.GetPwdDirectory(), name);
            if (!File.Exists(path))
                return;
            try
            {
                txt.Text = PasswordFileHelper.LoadPasswordFromFile(path);
                loadedPath = path;
                lbl.Text = "已加载。";
            }
            catch (Exception ex)
            {
                txt.Text = "";
                lbl.Text = ex.Message;
            }
        }

        cb.SelectionChanged += (_, _) => LoadSelected();
        btnDerive.Click += (_, _) => txt.Text = PasswordFileService.GenerateSystemDerivedPassword();

        var btnSave = new Button { Content = "保存", MinWidth = 88 };
        var btnClose = new Button { Content = "关闭", MinWidth = 88 };
        btnClose.Click += (_, _) => Close();

        btnSave.Click += (_, _) =>
        {
            if (cb.SelectedItem is not string name)
            {
                _ = Messages.ShowAsync(this, "提示", "请先选择密码文件。");
                return;
            }

            var path = Path.Combine(PasswordFileService.GetPwdDirectory(), name);
            if (!File.Exists(path))
                return;
            if (!string.Equals(loadedPath, path, StringComparison.OrdinalIgnoreCase))
            {
                _ = Messages.ShowAsync(this, "提示", "请先加载密码文件。");
                return;
            }

            var password = txt.Text ?? "";
            if (!PasswordFileService.ValidateComplexity(password))
            {
                _ = Messages.ShowAsync(this, "错误", "密码复杂度不足。");
                return;
            }

            try
            {
                PasswordFileService.SavePassword(password, path);
                Saved = true;
                loadedPath = path;
                lbl.Text = "已保存。";
            }
            catch (Exception ex)
            {
                _ = Messages.ShowAsync(this, "错误", ex.Message);
            }
        };

        Opened += (_, _) => LoadSelected();

        Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(16),
            Spacing = 10,
            Children =
            {
                new TextBlock { Text = "选择文件：" },
                cb,
                btnDerive,
                new TextBlock { Text = "密码（可编辑）：" },
                txt,
                lbl,
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    HorizontalAlignment = HorizontalAlignment.Right,
                    Children = { btnSave, btnClose }
                }
            }
        };
    }
}
