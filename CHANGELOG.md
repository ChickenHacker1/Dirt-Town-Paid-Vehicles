# Paid Vehicles changelog

**Paid Vehicles 0.2.26** supports Dirt Town 0.2.0 Steam build 27366926 with Mod Loader 4.0.1.

| Version | Changes |
| --- | --- |
| **0.2.26** | Fixed a bug that gave every site a separate fleet. Regular sites now share vehicle, attachment, and trailer ownership through the player profile. Sites with **Map-only ownership** enabled keep a separate fleet in each terrain save. |
| **0.2.25** | This beta focuses on single-map pricing, starting equipment, and map-only ownership. Cross-map fleets and linked saves are deferred. |
| **0.2.20** | An editor-owned starter vehicle grants the attachment fitted by the map author. |
| **0.2.19** | Owned vehicles dispatch with an empty mount when the selected optional attachment is unowned. |
| **0.2.17** | The Pricing editor keeps **Save** at the bottom left and **Cancel** at the bottom right while the settings and price preview scroll above them. |
| **0.2.16** | The map editor shows the pricing-weight directions directly above the weights table. |
| **0.2.15** | The map editor’s equipment price preview grows and shrinks with the Pricing window in both stacked and side-by-side layouts. |
| **0.2.14** | Sell an owned vehicle directly from its Forward Station panel. Confirm the displayed payout to automatically despawn deployed copies and receive 75% of the current Shop price without a return fee. |
| **0.2.7** | Shop purchases and vehicle sales use the active Cash Control wallet on opted-in maps. |
| **0.2.5** | Map authors can set an exact **Map price** for an item and choose whether to **Honor external price overrides**. Exact map prices apply in all three pricing modes. |
| **0.2.4** | The editor gained a searchable **Price preview** for loaded stock and modded vehicles, attachments, and trailers. Quotes update as map price weights are edited. |
| **0.2.3** | Map authors can mark a placed vehicle **Owned** in its info panel. A new single-player run starts with that model available for entry and dispatch. |
| **0.2.2** | **Map-only ownership** gives an opted-in map its own terrain-save fleet. The setting takes effect the next time the site loads. |
| **0.2.1** | Owned vehicles can be sold through the Forward Station Shop for 75% of the current Shop price. A deployed vehicle must be returned before it can be sold. |

For purchases made in an older regular-site save, open that save once and save or leave the site normally to carry its purchases into the shared fleet. Any sales already recorded in the shared fleet still take precedence.

## Three-site ownership check

Use the same single-player profile on three disposable saves. In the map editor’s **Pricing** panel, leave **Map-only ownership** off on sites A and B and turn it on for site C. Give all three sites a Forward Station and pick a vehicle that starts unowned on all three. Make sure you can afford it twice.

- [ ] **Site A.** Buy the vehicle, then save and leave the site normally.
- [ ] **Site B.** Confirm the vehicle shows **Owned** in the Shop and can be dispatched without paying again.
- [ ] **Site C.** Confirm the same model is still for sale. Buy it for C’s fleet, then save and leave.
- [ ] **Site B.** Sell the vehicle and save. Reopen A’s earlier save and confirm the vehicle is for sale. Reopen C and confirm its copy is still owned.

## Additional beta checks

Use a disposable single-player save and two saved local maps so you can test purchases, sales, and map editing with separate fleets.

- [ ] **Buy and dispatch.** In **Forward Station → Shop**, buy an unowned vehicle. The displayed price leaves your balance once and its model becomes available for entry and dispatch. Return to the Shop and verify that it shows as owned.
- [ ] **Dispatch a starter loader.** Mark a Large wheel loader **Owned** and fit a rock bucket. Start a fresh save on that map and check that the loader and rock bucket are owned and can be dispatched together. Repeat with **None** in a fresh save and check that the editor grants just the loader.
- [ ] **Sell a deployed vehicle.** Dispatch the purchased vehicle. Select it at the Forward Station, choose **Sell vehicle** beside **Despawn**, and confirm the displayed payout. Check that the vehicle despawns, the model leaves the fleet, and your balance increases by exactly 75% of the current Shop price. Reopen the map and check that the sale persisted.
- [ ] **Set prices in the editor.** Open **Pricing**, adjust a weight, and check that **Price preview** updates. Resize the window vertically and check that the preview shows more rows as the window grows. Set an exact **Map price** for one item, save, and check the Shop quote. If an item already has an external price override, toggle **Honor external price overrides** and compare its quote.
- [ ] **Start with an owned model.** Place a vehicle, select it, check **Owned**, and save the map. Start a new run and check that the model is available without a purchase.
- [ ] **Isolate fleets.** Enable **Map-only ownership** on two maps. Buy a model on one and verify that the other has its own fleet. Open a second save on the first map and check that it uses its own saved fleet.
- [ ] **Use a Cash Control wallet.** Enable Cash Control on a test map with enough starting cash. Buy and sell a vehicle there and check the debits and proceeds in that wallet. Open a map in a different cash scope and check its separate balance.
