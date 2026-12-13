# Paid Vehicles for Dirt Town

Buy vehicles, attachments, and trailers in the Forward Station Shop to unlock them for dispatch. Ownership is stored in the active single-player save. The Shop prices supported modded equipment from its specifications. Authors can provide prices, and players can override them.

## Requirements

This version targets Windows x64, Dirt Town build `5c25db8fe242`, and [Dirt Town Mod Loader 2.4.0](https://www.nexusmods.com/dirttown/mods/87).

## Build and test

Run these commands from the repository root in an x64 Visual Studio Developer Command Prompt. Set the SDK path to the directory containing `modloader.h`.

```bat
paid-vehicles\build.cmd "C:\path\to\Dirt Town\mods\mod_loader\sdk"
paid-vehicles\tests\run-shop-navigation.cmd "C:\path\to\Dirt Town\mods\mod_loader\sdk"
```

The build writes the installable mod to `paid-vehicles/package/paid_vehicles`. With Dirt Town closed, copy that entire folder into the game's `mods` directory.

## Documentation

- [Installation, pricing, and troubleshooting](paid-vehicles/README.md)
- [Pricing guide for mod authors](paid-vehicles/MOD-AUTHOR-GUIDE.md)
- [Ownership API for code mods](paid-vehicles/package/paid_vehicles/OWNERSHIP-API.md)
- [Third-party licenses](paid-vehicles/package/paid_vehicles/THIRD-PARTY-LICENSES.txt)
