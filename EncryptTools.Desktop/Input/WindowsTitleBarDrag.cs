using System;
using System.Runtime.InteropServices;
using Avalonia.Controls;

namespace EncryptTools.Desktop.Input
{
    internal static class WindowsTitleBarDrag
    {
        private const uint WmNcHitTest = 0x0084;
        private const int HtClient = 1;
        private const int HtCaption = 2;
        private const int TitleBarHeight = 44;
        private const int WindowButtonsWidth = 138;
        private static SubclassProc? _subclassProc;

        public static void Attach(Window window)
        {
            IntPtr handle = window.TryGetPlatformHandle()?.Handle ?? IntPtr.Zero;
            if (handle == IntPtr.Zero)
                return;
            _subclassProc ??= Subclass;
            SetWindowSubclass(handle, _subclassProc, 1, 0);
        }

        private static IntPtr Subclass(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam, IntPtr id, UIntPtr refData)
        {
            IntPtr result = DefSubclassProc(hWnd, message, wParam, lParam);
            if (message != WmNcHitTest || result != new IntPtr(HtClient))
                return result;

            long packed = lParam.ToInt64();
            int screenX = unchecked((short)(packed & 0xFFFF));
            int screenY = unchecked((short)((packed >> 16) & 0xFFFF));
            if (!GetWindowRect(hWnd, out Rect rect))
                return result;

            int localX = screenX - rect.Left;
            int localY = screenY - rect.Top;
            int width = rect.Right - rect.Left;
            if (localY >= 0 && localY < TitleBarHeight && localX >= 0 && localX < width - WindowButtonsWidth)
                return new IntPtr(HtCaption);
            return result;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct Rect
        {
            public int Left;
            public int Top;
            public int Right;
            public int Bottom;
        }

        private delegate IntPtr SubclassProc(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam, IntPtr id, UIntPtr refData);

        [DllImport("comctl32.dll", SetLastError = true)]
        private static extern bool SetWindowSubclass(IntPtr hWnd, SubclassProc proc, UIntPtr id, UIntPtr refData);

        [DllImport("comctl32.dll")]
        private static extern IntPtr DefSubclassProc(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam);

        [DllImport("user32.dll")]
        private static extern bool GetWindowRect(IntPtr hWnd, out Rect rect);
    }
}
