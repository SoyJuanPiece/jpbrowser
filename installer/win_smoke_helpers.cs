// win_smoke_helpers.cs — utilidades para el smoke test de Windows en CI
// (añadir con Add-Type -Path; el here-string de PowerShell no puede vivir
// indentado dentro de un bloque YAML)
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public partial class JpW {
  [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Rr, B; }
  [StructLayout(LayoutKind.Sequential)] public struct P { public int X, Y; }

  [DllImport("user32.dll")]
  public static extern bool GetClientRect(IntPtr h, out R r);

  [DllImport("user32.dll")]
  public static extern bool ClientToScreen(IntPtr h, ref P p);

  delegate bool EnumProc(IntPtr h, IntPtr l);

  [DllImport("user32.dll")]
  static extern bool EnumWindows(EnumProc cb, IntPtr l);

  [DllImport("user32.dll")]
  static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);

  [DllImport("user32.dll", CharSet = CharSet.Unicode)]
  static extern int GetWindowText(IntPtr h, StringBuilder s, int max);

  [DllImport("user32.dll", CharSet = CharSet.Unicode)]
  static extern int GetClassName(IntPtr h, StringBuilder s, int max);

  [DllImport("user32.dll")]
  static extern bool IsWindowVisible(IntPtr h);

  static List<IntPtr> WindowsOf(int pid){
    var res = new List<IntPtr>();
    EnumWindows(delegate(IntPtr h, IntPtr l){
      uint wpid;
      GetWindowThreadProcessId(h, out wpid);
      if(wpid == (uint)pid) res.Add(h);
      return true;
    }, IntPtr.Zero);
    return res;
  }

  static string Title(IntPtr h){
    var sb = new StringBuilder(512);
    GetWindowText(h, sb, sb.Capacity);
    return sb.ToString();
  }

  static string Klass(IntPtr h){
    var sb = new StringBuilder(256);
    GetClassName(h, sb, sb.Capacity);
    return sb.ToString();
  }

  // dump: "hwnd|clase|titulo|visible; ..." de todas las ventanas del proceso
  public static string Dump(int pid){
    var sb = new StringBuilder();
    foreach(var h in WindowsOf(pid)){
      sb.Append("0x").Append(h.ToInt64().ToString("X"))
        .Append(" cls=").Append(Klass(h))
        .Append(" vis=").Append(IsWindowVisible(h))
        .Append(" title='").Append(Title(h)).Append("'; ");
    }
    return sb.ToString();
  }

  // título de la ventana de JPBrowser (identificada por su clase)
  public static string TitleByClass(int pid, string cls){
    foreach(var h in WindowsOf(pid)){
      if(Klass(h) == cls) return Title(h);
    }
    return "";
  }
}

// mensajes de teclado/ratón directos a la ventana (no dependen del foco)
public partial class JpW {
  [DllImport("user32.dll")] static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static void PostKey(IntPtr h, int vk){
    PostMessage(h, 0x100, (IntPtr)vk, IntPtr.Zero);   // WM_KEYDOWN
    PostMessage(h, 0x101, (IntPtr)vk, IntPtr.Zero);   // WM_KEYUP
  }
  public static void PostChar(IntPtr h, int ch){
    PostMessage(h, 0x102, (IntPtr)ch, IntPtr.Zero);   // WM_CHAR
  }
  public static void PostClick(IntPtr h, int x, int y){
    IntPtr lp = (IntPtr)(((y & 0xFFFF) << 16) | (x & 0xFFFF));
    PostMessage(h, 0x201, (IntPtr)1, lp);             // WM_LBUTTONDOWN
    PostMessage(h, 0x202, (IntPtr)1, lp);             // WM_LBUTTONUP
  }
}
