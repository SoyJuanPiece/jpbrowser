// win_smoke_helpers.cs — utilidades para el smoke test de Windows en CI
// (añadir con Add-Type -Path; el here-string de PowerShell no puede vivir
// indentado dentro de un bloque YAML)
using System;
using System.Runtime.InteropServices;

public class JpW {
  [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Rr, B; }
  [StructLayout(LayoutKind.Sequential)] public struct P { public int X, Y; }

  [DllImport("user32.dll")]
  public static extern bool GetClientRect(IntPtr h, out R r);

  [DllImport("user32.dll")]
  public static extern bool ClientToScreen(IntPtr h, ref P p);
}
