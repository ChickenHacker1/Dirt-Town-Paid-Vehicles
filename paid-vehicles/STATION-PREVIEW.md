# Forward Station preview

Paid Vehicles 0.1.2 adds an optional test of the native Forward Station's vehicle list and order button. It targets single-player Dirt Town build `5c25db8fe242` with loader 2.4.0. This test uses a configured fleet to exercise the filter before the purchasing code can supply ownership. It does not charge the player or change vehicle ownership in the save.

1. With Dirt Town closed, move the previous Paid Vehicles ZIP out of the loader's mods folder. Install 0.1.2 and run the game once to generate `mod_configs/paid_vehicles.ini`.
2. Close the game, set `station preview = on` and set `preview vehicle rows = dozer` in that INI file. Restart and check that `mods/modloader.log` reports **Station preview enabled**.
3. Open a disposable single-player site. The Vehicles tab should retain the crawler dozer if the underlying save makes it available. Other vehicles, including Workshop vehicles, should be absent. Check an eligible dozer dispatch and send-back, plus the Attachments, Trailers and Shop views.
4. To test an empty fleet, set `preview vehicle rows` to an ID that does not exist, such as `no_test_vehicle`, and restart. To restore the normal station, set `station preview = off` and restart.

The two station visibility hooks preserve native eligibility checks for test-fleet vehicles. A separate guard applies to the local station order callback. The F10 spawner and other direct spawn APIs remain outside this test. The purchase catalog and per-save, per-unit ownership still need integration before enabling the filter for normal play.
