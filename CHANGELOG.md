# Paid Vehicles changelog

**Paid Vehicles 0.3.13** supports Dirt Town 0.2.0 Steam build 27366926 with Mod Loader 4.0.1.

| Version | Changes |
| --- | --- |
| **0.3.13** | The **Starting equipment** picker reads bundled map recipes and preselects the vehicles marked **Owned** in the editor, including the starters on Valley and Flower Hill. |
| **0.3.12** | Vanilla vehicles appear at the top of the **Starting equipment** picker. Players can choose available attachments and trailers as starting equipment too. |
| **0.3.11** | Choose which available stock and mod vehicle models start owned for free. The picker starts from the map's starting fleet, and grants follow the new save's fleet isolation setting. |
| **0.3.10** | Preview Shop prices for available equipment while editing detailed price weights for a new save. The overall multiplier appears above the other weights and stays synchronized with the main settings panel. The two-pane layout uses Dirt Town Shared GUI 0.1.3. |
| **0.3.9** | Sell owned attachments and trailers from the Shop or their Forward Station panels. Sales use the same resale percentage as vehicles. Return all deployed copies of an attachment or trailer to the depot before selling it. |
| **0.3.8** | Set vehicle resale to 0–100% in the map editor and override it in **New Save Settings**. The default remains 75%. All equipment sold by Paid Vehicles, including attachments and trailers, must be available in Dirt Town's dispatch list. |
| **0.3.7** | Vehicle purchases require the game to list the model for dispatch. Previously purchased vehicles excluded from dispatch are marked **Unavailable** and remain eligible for resale. |
| **0.3.6** | Clarified that the entry option applies to unowned vehicles already spawned when the map starts. Set the overall multiplier to **0** to make calculated Shop prices free. A detailed weight of **0** disables that spec's influence. |
| **0.3.5** | **Dirt Town Shared GUI** now hosts New Save Settings. A **Detailed price weights** button opens a separate window for individual weights. |
| **0.3.4** | Choose fleet isolation, entry to unowned map vehicles, and calculated price weights in the shared **New Save Settings** dialog. The overall multiplier is shown first, with individual weights available on demand. New saves start from map defaults and remember the player's choices. |
| **0.3.3** | Placed vehicles allow entry by default. Taking the driver's seat claims the vehicle for the active fleet. Map authors can enable **Restrict access to unowned vehicles** in the Pricing panel. Mission access grants remain temporary. |
| **0.3.2** | Mission deliveries fit the stock wheel loader and excavator buckets. Compatible Workshop vehicles can use their declared starting attachment. Haulers retain their built-in cargo beds. Fixed the placement API's heading conversion. |
| **0.3.1** | Added a named-vehicle API for coordinate-based spawning and temporary access to a single vehicle. Dynamic Missions uses it to deliver and lend equipment for accepted missions. |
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
- [ ] **Choose starting equipment.** Create an isolated save, uncheck a map starter, and select another vehicle, an attachment, and a trailer. Check that the selected equipment is available at the Forward Station at no cost. Sell an item, save, and confirm that it remains sold when you continue.
- [ ] **Sell a deployed vehicle.** Dispatch the purchased vehicle. Select it at the Forward Station, choose **Sell vehicle** beside **Despawn**, and confirm the displayed payout. Check that the vehicle despawns, the model leaves the fleet, and your balance increases by exactly 75% of the current Shop price. Reopen the map and check that the sale persisted.
- [ ] **Set prices in the editor.** Open **Pricing**, adjust a weight, and check that **Price preview** updates. Resize the window vertically and check that the preview shows more rows as the window grows. Set an exact **Map price** for one item, save, and check the Shop quote. If an item already has an external price override, toggle **Honor external price overrides** and compare its quote.
- [ ] **Start with an owned model.** Place a vehicle, select it, check **Owned**, and save the map. Start a new run and check that the model is available without a purchase.
- [ ] **Isolate fleets.** Enable **Map-only ownership** on two maps. Buy a model on one and verify that the other has its own fleet. Open a second save on the first map and check that it uses its own saved fleet.
- [ ] **Use a Cash Control wallet.** Enable Cash Control on a test map with enough starting cash. Buy and sell a vehicle there and check the debits and proceeds in that wallet. Open a map in a different cash scope and check its separate balance.
