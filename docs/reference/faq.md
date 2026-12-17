# XIUI+ setup and troubleshooting

**How do I choose which windows to replace?**

Run `/xiuiplus setup` and pick *Use XIUI+* or *Use game HUD* for each window. If two copies remain, check the corresponding native window in the HUD settings and whether a second addon draws the same display. See [first-load setup](setup.md).

**Why are my hotkeys opening game macros?**

Check that the correct bar and palette are active, the slot has an action, and the key is assigned. Check *Replace native macros* if you want XIUI+ to own native macro combinations. With Full mode, use the bar's binding priority option for overlapping shortcuts. Chat input, editing and some game menus can still take priority. A bar set to appear only with Ctrl or Alt has a separate option for bindings while hidden.

**Can I keep the crossbar and use native chat controls?**

Yes. Turn off the controller navigation options for chat or settings individually. If the triggers stop working, compare `/xiuiplus controller status` and `/xiuiplus actionbars status` before and after zoning or reloading. Include whether the native macro header appeared. See [controller support](controller-support.md).

**Why doesn't /satchel open my bags?**

In *Inventory → Satchel*, check that the module and *Override /satchel* are enabled. Run `/xiuiplus satchel status` to see the current window and inventory state. Use `/xiuiplus satchel open` to open the grid directly. If it stays hidden after zoning, include the status output and whether a game menu was open in your report.

**How do I keep my layout when updating?**

Save with `/xiuiplus save sync` and wait for confirmation. With the plugin unloaded, back up the entire `config/XIUIplus` folder under your game install, including `profiles`. Keep that backup until you have checked your bars, macros and icons. Restore files only while XIUI+ is unloaded.

**What should I include in a bug report?**

Include the XIUI+ version, server, client, platform and the steps leading to the problem. Tell us which menu was open, whether you were zoning and which input device you used. If safe, try once with other HUD or input addons disabled, then add them back one at a time. For crashes, include the time, faulting module and exception code if available. Remove private chat, account information and credentials from anything you share.
