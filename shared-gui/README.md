# Dirt Town Shared GUI 0.1.3

This directory contains the source of the companion runtime included with Paid Vehicles. It hosts the **New Save Settings** panel and lets mods register their own sections. The runtime supports Dirt Town 0.2.0 Steam build 27366926 (`25c710534b58`) with Mod Loader 4.0.1.

Build from an x64 Visual Studio developer shell. Pass the path to the Mod Loader SDK if it differs from the default in the script.

```bat
shared-gui\build.cmd "E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk"
```

The build uses the repository's pinned ImGui sources and writes the DLL to `shared-gui/package/dirt_town_shared_gui`. For distribution, ZIP the `dirt_town_shared_gui` folder with its manifest and ImGui license. Players place that ZIP alongside their mods and install one copy of the runtime.

[Provider API](new_save_api.h) · [ImGui license](package/dirt_town_shared_gui/IMGUI-LICENSE.txt)
