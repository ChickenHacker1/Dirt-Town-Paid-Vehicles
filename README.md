# Paid Vehicles 0.1.16

Paid Vehicles adds save-backed equipment purchases to the Forward Station. Open a site and press **Alt+V** to show or refresh the price scanner for official format 2 files. Press **Alt+N** to cycle through those quotes. Both keys can be changed in the loader settings.

Code mods can query, grant, or revoke equipment ownership through the [ownership API](package/paid_vehicles/OWNERSHIP-API.md).

## Install

With Dirt Town closed, copy the entire `package/paid_vehicles` folder into the game's `mods` folder alongside `mod_loader`. The resulting path ends in `mods/paid_vehicles/paid_vehicles.dll`. This code mod targets the Windows x64 community loader 2.4.0 SDK.

The HUD reads unpacked mod folders under the local Dirt Town profile and the game's Steam library Workshop directory. Each definition must have a format 2 manifest directly in its mod folder. Scanning files can include a disabled mod and cannot attest to station availability. An empty catalog means no matching definitions were discovered. For multiple local profiles use the CLI with an explicit root.

## Troubleshooting

Paid Vehicles writes a timestamped file under `mods/logs/paid_vehicles` each time Dirt Town starts. It keeps the current session and the two most recent previous sessions. If another process holds an older file open, the log records the cleanup failure and the next launch retries it. These messages also go to `mods/modloader.log`.

The first entry gives the mod version, game build, loader version, and process ID. Each entry identifies the affected component, including Shop, Workshop import, price scanning, dispatch, and ownership. For a bug report, include the session where the issue occurred and the steps that triggered it.

## Pricing and verification

Edit `prices.toml` beside the DLL to set positive integer reference prices or a per-item override. The defaults are provisional gameplay values. Haulers with a single measurable hopper use the official articulated hauler as their reference. Half the base price is fixed and half scales with relative cargo space. The estimate uses the sloped sides, upright walls, front-to-lip length and declared heap height. A hauler with missing geometry keeps its base before the drivetrain adjustment. Exact overrides take priority.

Dozers use the official crawler dozer as the pricing reference. Before the transmission adjustment, the price is 25% fixed, 30% proportional to blade face area, 25% proportional to total body mass, and 20% tied to the drive, split equally between engine power and rated track push at stall. Each measurement is relative to the crawler's. A missing measurement keeps its share at the reference value. Set `[vanilla].dozer` to change the anchor or use `[overrides]` to set an exact item price.

Loaders with measurable buckets scale from the official large wheel loader and bucket. The bucket adjustment uses the relative product of width, depth and height raised to the 0.75 power. The price grows more slowly than bucket size. The scanner reads declared bucket dimensions or estimates the working envelope from the bucket's side profile and cut face. A bracket's default bucket can supply measurements when its definition shares the mod manifest. Loaders without comparable bucket dimensions use the reference before the drivetrain adjustment.

Excavators use the same bucket geometry estimate, compared with the stock digging bucket profile. Half of the excavator's base price scales with its relative bucket size. For a bucket built out of soil-contact boxes, the scanner can estimate depth by projecting pitch-rotated plates along the fore-aft axis. These are geometric comparisons. Rated bucket volume, payload and deck capacity require explicit specifications. The official deck table only identifies the body that carries equipment.

Automatic vehicle quotes account for engine size when the definition supplies it. Non-dozer tracked and wheeled machines use engine power. Road drives use declared peak torque. The engine multiplier is 88% fixed plus 12% times the square root of the ratio to its reference. The stock large loader, hauler, excavator and pickup supply their own references. Other power-driven categories use the crawler's power as a provisional reference. The transmission multiplier changes by 2 percentage points per forward gear relative to four forward gears on a wheel drive or three on a road drive. Wheel drives also change by 1 point per reverse gear relative to one. Hydrostatic drives change by 1.5 points per selectable range relative to two for excavators or three for other tracked equipment. The vanilla prices serve as the reference quotes, and exact item overrides take priority.

Standalone modded buckets scale from the stock large loader bucket's price, size and mass. The capacity estimate uses the clear load width, depth and wall height when available, with a triangular allowance for heap height. It can also use the kit's basic bucket dimensions or a measured envelope. Other tools scale from the stock pallet forks using tool mass and lateral span. Cutting-face width takes priority over the span of the tool's shapes. With partial measurements, the estimate uses the available data. Set `[prices].bucket` or `[prices].attachment` to tune the reference quotes, or use `[overrides.<mod_id>]` with the attachment's item ID to set an exact price.

### Author prices and player overrides

Use price comments in `mod.toml` for Steam Workshop releases. Dirt Town's built-in publisher omits extra files, including `paid-vehicles.toml`. A complete folder download can include the separate file. The [mod author guide](MOD-AUTHOR-GUIDE.md) shows both formats and how to check a quote.

For a player override that survives mod updates, create `mod_configs/paid_vehicles/prices.toml` in the Dirt Town installation folder. Use the pack's manifest `id` after `overrides.`, then its item IDs.

```toml
[overrides.my_tool_pack]
heavy_rock_bucket = 10000
```

Paid Vehicles uses the personal override first, then any override beside the DLL, then the author's sidecar price, then the author's manifest comment, then the calculated quote. Individual invalid prices fall through to the next source. Switch to another Shop tab and back to load edits.

### Verify prices

From an x64 Visual Studio developer prompt, run `build.cmd` from this directory. To use a different SDK location, pass the folder containing `modloader.h` as the first argument. To preview a specific set of files, run:

```powershell
.\build\price-preview.exe .\package\paid_vehicles\prices.toml 'C:\path\to\extracted-kit\examples'
```

On game build `5c25db8fe242`, open **Forward Station → Shop** in a single-player site. Select **Vehicles**, **Attachments**, or **Trailers**, choose an item, and confirm the purchase. The game debits the balance and makes the item available on its dispatch tab immediately. A vehicle order that includes a separate fitted attachment requires ownership of that attachment. A normal game save keeps both the debit and ownership. Loading an earlier save restores the equipment and balance from that point.

Ownership covers one unit per model per save. Equipment already placed on the map stays in the world. Its dispatch listing depends on a Paid Vehicles purchase, including equipment already fitted to a vehicle. F10 and other debug spawn routes are outside the station gate. Set `vehicle ownership = off` in `mod_configs/paid_vehicles.ini` and restart to restore the standard dispatch rules. Set `vehicles shop = off` to disable the added catalogs. The game keeps previous purchase records in the save.

The Attachments and Trailers tabs use the game's dispatch catalog. Stock items already sold by the game keep their Shop prices. Stock items newly offered for sale use provisional prices, which can be overridden by native item ID under `[vanilla]` in `prices.toml`. A modded attachment receives its calculated quote when the game exposes that attachment in the dispatch catalog. Materials use the game's Shop, and the Forward Station remains available as a delivery point.

The Vehicles Shop includes every vehicle row accepted by Dirt Town. A new stock or modded vehicle without pricing metadata gets a provisional quote under Other. On this public build, Dirt Town may mistake Workshop vehicle packs for maps. Paid Vehicles links installed format 2 packs with seated vehicles into the game's native mods folder before the game scans it. Existing local mods take priority. Junctions point to the Workshop downloads, so the mod files are shared and Steam can update them in place. Newly subscribed packs appear when the game next loads its vehicle catalog. If the loader starts after that scan, the Shop prepares the links and asks for a restart. Set `import Workshop vehicles = off` to stop creating new links.

After building, run `tests\run-shop-navigation.cmd` from an x64 Visual Studio developer prompt to check price override precedence, Shop navigation, purchases, dispatch authorization, and ownership API changes restored from a simulated save. Pass the SDK folder as the first argument if you used a custom SDK path for the build.

The CLI and DLL share the same pricing scanner. The [Forward Station preview](STATION-PREVIEW.md) describes the older test-fleet mode, which can run with vehicle ownership switched off.
