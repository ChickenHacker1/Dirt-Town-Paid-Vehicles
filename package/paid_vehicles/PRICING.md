# Pricing tuning

Open a saved local map in Dirt Town's site editor and select **Pricing** on the bottom toolbar. Check **Set** beside the fields this map should supply, enter the values, then choose **Save map pricing**. Unchecked fields follow the player's fallback mode. **Clear map values** unchecks every field, and **Cancel** discards the draft. Alt+V in gameplay opens the read-only price preview.

The editor writes a versioned companion named `<map>.paid-vehicles.toml` beside `<map>.toml` under `Dirt Town/<profile>/sites/<map>/`. Keep both files together when copying a map to another profile. The companion stores only values authored for that map. The separately named `paid-vehicles.toml` in equipment mod folders sets exact prices for those items.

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

Every control defaults to **1**, which gives the original prices. Component weights accept **0–10**. A weight of **0** uses the reference value for that component. Values above **1** amplify the effect of a measurement differing from its reference. Missing measurements keep their usual fallback. The overall multiplier accepts **0.01–10** and applies once to the final calculated price. Paid Vehicles keeps its existing rounding steps and bounds generated prices to positive whole currency amounts.

Exact per-item prices use the entered amount. For mods, personal `[overrides.<mod_id>]` prices take priority, followed by packaged overrides, author sidecar prices, and author manifest prices. For stock equipment, personal `[vanilla]` prices take priority over packaged `[vanilla]` prices by native item ID. Category baselines under `[prices]` feed calculated prices. The package also accepts the legacy packaged vanilla anchors for modded dozer, loader, and excavator comparisons. Purchases already completed and native Materials prices use their existing values.

For reproducible CLI quotes, pass the optional global tuning file, native map file, and personal exact prices file to the preview executable. `--map` resolves the companion beside the supplied native map. To select a fallback mode for one run, pass any table value using the quoted `--mode` argument.

```powershell
.\build\price-preview.exe .\package\paid_vehicles\prices.toml 'C:\path\to\mods' --map 'C:\path\to\Valley.toml' --tuning 'C:\path\to\tuning.toml' --player-prices 'C:\path\to\prices.toml'
```
