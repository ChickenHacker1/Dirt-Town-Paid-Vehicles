# Set prices for your Dirt Town mod

Paid Vehicles 0.1.14 and later accepts optional author prices for items in official format 2 packs. Use the item `id` from each `[[item]]` entry in your manifest and set its price in positive whole dollars. Items without a valid price use the calculated quote.

## Publish through Dirt Town's Workshop uploader

Add one `# paid-vehicles:` comment per priced item to your existing `mod.toml`. Keep the `#` on each line so Dirt Town reads it as a comment. Here is an example manifest for a pack that contains `rock_bucket.toml` and `grading_blade.toml`.

```toml
format = 2
id = "my_tool_pack"
name = "My Tool Pack"
author = "Your Name"
version = 1

# paid-vehicles: heavy_rock_bucket = 12500
# paid-vehicles: grading_blade = 6800

[[item]]
id = "heavy_rock_bucket"
file = "rock_bucket.toml"

[[item]]
id = "grading_blade"
file = "grading_blade.toml"
```

The built-in publisher uploads the manifest, files Dirt Town reads, and item pictures. It skips an extra `paid-vehicles.toml`. The official mod kit explains this in its README under **From the Steam Workshop** and in its description of the mod folder. For an existing Workshop item, raise the manifest's `version` before using **Update Workshop**.

## Distribute the complete mod folder

For a download that includes the whole mod folder, you can put `paid-vehicles.toml` beside `mod.toml` instead. Use the same item IDs.

```toml
[prices]
heavy_rock_bucket = 12500
grading_blade = 6800
```

If you include both forms, a valid sidecar price takes priority over a manifest comment for the same item.

## Verify the price

With your pack loaded and Paid Vehicles enabled, open **Forward Station → Shop** and check the item's quote. You can also press **Alt+V** and cycle through the price preview with **Alt+N**. The preview reports an overridden quote from the pack as `author price`. A player override wins and appears as `player override`.

Players can put their own prices in `mod_configs/paid_vehicles/prices.toml` inside the Dirt Town installation folder. For this example, an override for the rock bucket would look like this.

```toml
[overrides.my_tool_pack]
heavy_rock_bucket = 10000
```

For code that needs to read or change ownership, see the [ownership API](package/paid_vehicles/OWNERSHIP-API.md).
