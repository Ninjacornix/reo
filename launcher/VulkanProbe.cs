using System.Runtime.InteropServices;

namespace Outbreak.Launcher;

// Issue #130: the Vulkan loader (vulkan-1.dll) is installed by the Vulkan SDK or
// runtime even when the graphics card has no Vulkan driver, so its presence does
// not mean the GPU renderer can start. Ask the loader for a real device instead.
public static class VulkanProbe {
    public sealed record Result(bool Usable, string Reason, bool LoaderPresent = true) {
        public bool UseSoftware(bool requested) => !Usable && requested;
        public bool CanLaunch(bool softwareRequested) => LoaderPresent || softwareRequested;
    }
    static Result? cached;

    // Windows only; other systems keep the loader-file check.
    public static Result Check() => cached ??= Probe();
    // The finished result, or null while a background Check is still running.
    public static Result? Cached => cached;

    static Result Probe() {
        if (!OperatingSystem.IsWindows()) return new(true, "not probed on this system");
        if (!NativeLibrary.TryLoad("vulkan-1.dll", out nint library))
            return new(false, "no Vulkan loader (vulkan-1.dll)", LoaderPresent: false);
        try {
            var create = Marshal.GetDelegateForFunctionPointer<CreateInstance>(
                NativeLibrary.GetExport(library, "vkCreateInstance"));
            var enumerate = Marshal.GetDelegateForFunctionPointer<EnumerateDevices>(
                NativeLibrary.GetExport(library, "vkEnumeratePhysicalDevices"));
            var destroy = Marshal.GetDelegateForFunctionPointer<DestroyInstance>(
                NativeLibrary.GetExport(library, "vkDestroyInstance"));
            var info = new InstanceCreateInfo { Type = 1 }; // VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO
            int created = create(ref info, 0, out nint instance);
            if (created != 0 || instance == 0)
                return new(false, "no Vulkan driver (vkCreateInstance returned " + created + ")");
            try {
                uint count = 0;
                int listed = enumerate(instance, ref count, 0);
                return listed == 0 && count > 0
                           ? new(true, count + " Vulkan device(s)")
                           : new(false, "no Vulkan graphics device (vkEnumeratePhysicalDevices returned " + listed + ")");
            } finally { destroy(instance, 0); }
        } catch (Exception error) when (error is EntryPointNotFoundException or SEHException or
                                                 InvalidOperationException or ArgumentException) {
            return new(false, "Vulkan check failed: " + error.Message);
        } finally {
            NativeLibrary.Free(library);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    struct InstanceCreateInfo {
        public int Type; public nint Next; public uint Flags; public nint ApplicationInfo;
        public uint LayerCount; public nint Layers; public uint ExtensionCount; public nint Extensions;
    }
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    delegate int CreateInstance(ref InstanceCreateInfo info, nint allocator, out nint instance);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    delegate int EnumerateDevices(nint instance, ref uint count, nint devices);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    delegate void DestroyInstance(nint instance, nint allocator);
}
