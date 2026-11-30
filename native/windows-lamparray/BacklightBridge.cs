using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;

public sealed class BacklightBridge {
  [DllImport("cfgmgr32.dll", CharSet=CharSet.Unicode)]
  static extern int CM_Get_Device_Interface_List_SizeW(out int len, ref Guid cls, string dev, int flags);
  [DllImport("cfgmgr32.dll", CharSet=CharSet.Unicode)]
  static extern int CM_Get_Device_Interface_ListW(ref Guid cls, string dev, [Out] char[] list, int len, int flags);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  static extern SafeFileHandle CreateFileW(string path, uint access, uint share, IntPtr sa, uint disposition, uint flags, IntPtr template);
  [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid guid);
  [DllImport("hid.dll")] [return: MarshalAs(UnmanagedType.U1)]
  static extern bool HidD_GetPreparsedData(SafeFileHandle h, out IntPtr p);
  [DllImport("hid.dll")] [return: MarshalAs(UnmanagedType.U1)]
  static extern bool HidD_FreePreparsedData(IntPtr p);
  [DllImport("hid.dll")] static extern int HidP_GetCaps(IntPtr p, [Out] ushort[] caps);

  static async Task<int> Exchange(FileStream f, int action, int input, int output) {
    byte[] tx = new byte[output];
    tx[1]=0x0A; tx[2]=1; tx[4]=(byte)action;
    using (var deadline = new CancellationTokenSource(2400)) {
      await f.WriteAsync(tx, 0, tx.Length, deadline.Token).ConfigureAwait(false);
      byte[] rx = new byte[input];
      while (true) {
        int count = await f.ReadAsync(rx, 0, rx.Length, deadline.Token).ConfigureAwait(false);
        if(count == 0) throw new IOException("Device stream closed.");
        if(count < 5 || rx[0] != 0 || rx[1] != 0x0A || rx[2] != 1 || rx[3] != 0) continue;
        return rx[4];
      }
    }
  }

  const string Interface = "72C3DD30-BD40-44AF-B4CA-EDE137397814";
  const uint QueryLevel = 0x00226000;
  const uint Standby = 256;
  const int MaxStep = 7;
  [DllImport("kernel32.dll", SetLastError=true)]
  static extern bool DeviceIoControl(SafeFileHandle handle, uint control, IntPtr input, uint inputLength,
      out uint state, uint outputLength, out uint completed, IntPtr overlapped);

  static string SinglePath(Guid cls, string instance) {
    int len;
    if(CM_Get_Device_Interface_List_SizeW(out len, ref cls, instance, 0) != 0 || len < 2)
      throw new IOException("Device interface unavailable.");
    char[] list = new char[len];
    if(CM_Get_Device_Interface_ListW(ref cls, instance, list, len, 0) != 0)
      throw new IOException("Device interface enumeration failed.");
    var paths = new string(list).Split(new char[]{'\0'}, StringSplitOptions.RemoveEmptyEntries);
    if(paths.Length != 1) throw new IOException("Expected one device interface.");
    return paths[0];
  }

  static SafeFileHandle Open(string path, uint access, uint flags) {
    var handle = CreateFileW(path, access, 3, IntPtr.Zero, 3, flags, IntPtr.Zero);
    if(!handle.IsInvalid) return handle;
    int error = Marshal.GetLastWin32Error();
    handle.Dispose();
    throw new System.ComponentModel.Win32Exception(error);
  }

  static FileStream Physical(string instance) {
    Guid hid; HidD_GetHidGuid(out hid);
    var handle = Open(SinglePath(hid,instance), 0xC0000000, 0x40000000);
    try {
      IntPtr p;
      if(!HidD_GetPreparsedData(handle,out p)) throw new IOException("Missing XSHID descriptor.");
      ushort[] cap = new ushort[32];
      try {
        if(HidP_GetCaps(p,cap) != 0x00110000 || cap[1]!=0xFFB0 || cap[0]!=1 || cap[2]!=65 || cap[3]!=65)
          throw new IOException("Unexpected XSHID descriptor.");
      } finally { HidD_FreePreparsedData(p); }
      return new FileStream(handle, FileAccess.ReadWrite, 1, true);
    } catch { handle.Dispose(); throw; }
  }

  public static int Map(int intensity) {
    if(intensity < 0 || intensity > 255) throw new ArgumentOutOfRangeException("intensity");
    return (intensity * MaxStep + 127) / 255;
  }

  static void Step(FileStream device, int action, bool dryRun) {
    if(!dryRun && Exchange(device,action,65,65).GetAwaiter().GetResult() != action)
      throw new IOException("Action75 rejected a brightness step.");
    Thread.Sleep(40);
  }

  public static void Run(string instance, bool dryRun, string stopFile) {
    uint before = UInt32.MaxValue;
    uint owner = UInt32.MaxValue;
    int current = -1;
    var changed = DateTime.UtcNow;
    FileStream device = null;
    try {
      using(var bridge = Open(SinglePath(new Guid(Interface),null), 0x80000000, 0)) {
        while(!File.Exists(stopFile)) {
          uint state, bytes;
          if(!DeviceIoControl(bridge,QueryLevel,IntPtr.Zero,0,out state,4,out bytes,IntPtr.Zero) || bytes!=4)
            throw new IOException("VHF query failed: "+ Marshal.GetLastWin32Error());
          if(state != before) {
            before = state;
            changed = DateTime.UtcNow;
          }
          uint intensity = state & 511;
          uint epoch = state >> 9;
          if(epoch != owner || intensity == Standby) {
            current = -1;
            owner = epoch;
            if(device != null) { device.Dispose(); device = null; }
          }
          if(intensity <= 255 && (DateTime.UtcNow - changed).TotalMilliseconds >= 180) {
            int target = Map((int)intensity);
            if(current != target) {
              try {
                if(!dryRun && device == null) device = Physical(instance);
                if(current < 0) {
                  for(int i=0; i<MaxStep; ++i) Step(device,2,dryRun);
                  current = 0;
                  Console.WriteLine("Homed using {0} down steps.", MaxStep);
                }
                // Advance one step per iteration so a new target can supersede this one.
                if(current != target) {
                  bool up = current < target;
                  Step(device,up ? 1 : 2,dryRun);
                  current += up ? 1 : -1;
                }
                Console.WriteLine("{0:HH:mm:ss.fff} intensity={1} target={2} step={3}{4}",DateTime.Now,intensity,target,current,dryRun ? " (dry run)" : "");
              } catch(Exception e) {
                Console.Error.WriteLine(e.Message);
                current = -1;
                if(device != null) { device.Dispose(); device = null; }
                // Bound a failed homing sequence. Restart the bridge to retry.
                throw;
              }
            }
          }
          Thread.Sleep(40);
        }
      }
    } finally { if(device != null) device.Dispose(); }
  }
}
