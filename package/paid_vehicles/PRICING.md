# Pricing tuning

When creating a single-player save, the Paid Vehicles section of **New Save Settings** starts with the map's fleet and access settings and the resolved price weights. Changing the overall multiplier or detailed weights there applies to that save's calculated prices. Authored and external exact prices follow the usual exact-price rules. Existing saves without their own settings continue to use map and global defaults.

Open a saved local map in Dirt Town's site editor and select **Pricing** on the bottom toolbar. Check **Set** beside the fields this map should supply, enter the values, then choose **Save**. Unchecked fields follow the player's fallback mode. **Clear map values** unchecks every field, and **Cancel** discards the draft. Alt+V in gameplay opens the read-only price preview.

The editor's **Price preview** shows the loaded Shop catalog, including stock and modded vehicles, attachments, and trailers. Search by name or item ID. Select a row to enter a positive whole **Map price**, set its current quote as the map price, or clear it. Quotes update as you edit the draft. With **global only** selected, the editor previews draft weights with global fallback. Gameplay in that mode uses global weights for calculated prices.

An exact map price takes priority in every player pricing mode. Keep **Honor external price overrides** checked to allow player, packaged, and equipment author prices for items without a map price. Clear it to price those items using the normal category baselines and applicable weights. Existing maps default to honoring external overrides. The editor stores this setting as `honor_external_prices` and the exact prices under `[equipment_prices]` in the map's pricing companion.

When sharing a career-style map, ship its pricing companion and make its required equipment pack available. The map's exact prices match Shop item IDs, so keep IDs stable when updating the pack.

The editor writes a versioned companion named `<map>.paid-vehicles.toml` beside `<map>.toml` under `Dirt Town/<profile>/sites/<map>/`. Keep both files together when copying a map to another profile. The companion stores only values authored for that map. The separately named `paid-vehicles.toml` in equipment mod folders sets exact prices for those items.

Turn on **Map-only ownership** and save the pricing settings to use a separate fleet of vehicles, trailers, and attachments. The setting is saved as `map_only_ownership = true` in the companion file. It takes effect the next time the site loads and applies in all three player pricing modes. **Clear map values** clears only price weights.

Turn on **Restrict access to unowned vehicles** to require ownership or a temporary access grant for vehicles placed on the site. The companion file stores it as `restrict_unowned_vehicle_access = true`. This toggle is off by default and takes effect when the site loads.

A new save starts with the vehicles the author marked **Owned** in their editor info panels and the attachments fitted to those vehicles. Players can adjust those grants and choose starting trailers in **New Save Settings → Starting equipment**. Added models are available at the Forward Station. With **Map-only ownership** enabled, ownership is saved with the terrain and tied to the local profile and map folder name. Turning map-only ownership off uses the ordinary fleet in the player profile. Turning it back on restores the separate fleet from the terrain save.

Set **Resale percentage** in the Pricing panel to a whole number from **0 to 100**. It applies to the current Shop price of vehicles, attachments, and trailers and defaults to **75%**. The companion file stores it as `resale_percentage` outside `[tuning]`. **New Save Settings** starts with the map's value and saves the player's choice for that run. Earlier saves without a resale percentage use the map's value.

Paid Vehicles creates `mod_configs/paid_vehicles/tuning.toml` in the game installation on the first launch, or on the next launch if the file is missing. It starts with `"map first, global fallback"` and every control set to `1.0`. Edit it with a text editor and keep `mode` above `[tuning]`. Paid Vehicles preserves existing files, and older files that omit `mode` use the default mode. If a missing file cannot be created, Paid Vehicles logs the failure and uses map values with built-in defaults as the fallback.

| `mode` | Fallback order for each field |
| --- | --- |
| `"map first, global fallback"` | Map, then global, then built-in defaults |
| `"global only"` | Global, then built-in defaults |
| `"map first, built-in defaults fallback"` | Map, then built-in defaults |

```toml
mode = "map first, global fallback"

[tuning]
scale = 1.25
cargo_space = 0
```

The Shop, price preview, and equipment quotes used by Dynamic Missions resolve prices for the active site. A missing or invalid value falls through to the next source for that field. Changing a price while a purchase is awaiting confirmation requires reviewing and confirming the updated quote.

| Control | Where it applies |
| --- | --- |
| Overall price multiplier | Calculated Paid Vehicles prices, including stock defaults and fallback quotes |
| Hauler cargo space | Estimated hopper size |
| Fitted loader / excavator bucket | The mounted bucket's working envelope |
| Dozer blade area | The blade's cutting face |
| Dozer body mass | Total mass of the machine's bodies |
| Engine power | Engine power where the model uses it |
| Road engine torque | Peak engine torque on road drives |
| Dozer track push | Rated rimpull at stall |
| Forward gears | Positive ratios on mechanical wheel and road drives |
| Reverse gears | Reverse ratios on wheel drives |
| Hydrostatic ranges | Selectable speed ranges |
| Standalone bucket size | Estimated bucket capacity |
| Standalone tool width | Working span of other attachments |
| Standalone bucket / tool mass | Mass of standalone buckets and attachments |

Every control defaults to **1**, which gives the original prices. Component weights accept **0–10**. A weight of **0** disables that spec's influence on the price. Values above **1** amplify the effect of a measurement differing from its reference. Missing measurements keep their usual fallback. The overall multiplier accepts **0–10** and applies once to the final calculated price. **0** makes calculated prices free, and exact prices still apply. Positive calculated prices round to whole currency amounts with a minimum of 1.

When external prices are allowed, modded equipment checks personal `[overrides.<mod_id>]` first, followed by packaged overrides, author sidecar prices, and author manifest prices. Stock equipment checks personal `[vanilla]` prices before packaged `[vanilla]` prices by native item ID. Category baselines under `[prices]` feed calculated prices. With external overrides enabled, packaged vanilla prices can also provide reference values for modded dozers, loaders, and excavators.

For reproducible CLI quotes, pass the optional global tuning file, native map file, and personal exact prices file to the preview executable. `--map` resolves the companion beside the supplied native map. To select a fallback mode for one run, pass any table value using the quoted `--mode` argument.

```powershell
.\build\price-preview.exe .\package\paid_vehicles\prices.toml 'C:\path\to\mods' --map 'C:\path\to\Valley.toml' --tuning 'C:\path\to\tuning.toml' --player-prices 'C:\path\to\prices.toml'
```
