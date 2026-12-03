# AVS QoL & Utilities Changelog

## v0.1.1
Initial release as "What's New?"

## v0.1.2
* Bundled **What's New?** into **AVS QoL & Utilities**
* Added **Restore Profile Diamonds**
* Added **Hide Blocked Users' Comments**
* Added **Basement Easter Egg** featuring Remi

## v0.1.3
* Fixed **What's New?** not immediately clearing the open Garage icon page or open Color Picker page upon closing
* Fixed **Hide Blocked Users' Comments** not keeping comments hidden after refreshing comment pages
* Added **Softbody Icons** (jello cosmetic physics, off by default)
* Added **Aspect Ratio Lock** (16:9 / 4:3 framing without blocking inputs on bars)
* Added **Remi Squeak** tap interaction with rate-limiting and FMOD audio limiting in the basement
* Added **Badgified** creator badge and **Options API** in-game toggles
* Updated mod logo to be Remi (clarification: Remi is my OC that I use everywhere)

## v0.1.31
* Replaced broken Options API pause menu with direct **AVS QoL** buttons in both **Pause** and **Options** menus
* Added **Softbody Intensity** and **Softbody Elasticity** snapping sliders + rotation-invariant momentum & Platformer jello physics
* Added **Comment Search** (`search-button.png` + `info.png`) with Discord-style filters, rate-limit-safe streaming, auto-resolved user IDs with cube preview, and a side **Profile** button
* Added **Shader & Object Optimizations** for smoother mobile performance
* Fixed **Badgified** creator badge scaling on profiles/popups and comment placement
* Renamed mod display title to **AVS QoL & Utilities**

## v0.1.32
* Fixed **Pause** settings button rendering a button inside a button
* Fixed missing **Profile** button texture beside comments
* Redesigned **Comment Search** into a dedicated left sidebar with a scrollable filter cell box, scalable page count, Profile shortcut, and circular **Play/Pause** auto-refresh toggle bypassing client-side cooldown
* Improved **Shader**, **Object**, and **Particle** optimizations (plus optional **Reduce Decoration Glow** and **Force Strip High Detail** toggles)

## v0.1.33
* Fixed comment filter cells overflowing/shifting outside the sidebar scroll box and reduced card font sizes for readability
* Fixed **Auto-Refresh** Play/Pause button shifting position and failing to revert back to Play
* Fixed manual and live **Comment Refreshing** using `resetCommentTimersForLevelID`
* Now this fuckass mod targets an actual image for the sidebar Profile button
* Widened the **Comment Search Sidebar** info popup and updated its guide for the new UI
* Added idle `ShaderLayer` FBO bypass, 2D (X+Y) decoration culling, and particle allocation optimization

## v0.1.34
* Fixed comment sidebar filter box only scrolling at the very top/bottom edges
* Styled sidebar filter cards and search input with warm comment-cell browns
* Targeted **`play.png`** and **`pause.png`** for the auto-refresh button
* Quadrupled **Softbody** slider ranges and added **Gravity Sag**, **Velocity Stretch**, **Momentum Wobble**, and **Damping** sliders + Robot/Spider support
* Added **Optimize Decoration Triggers**, HUD label quad caching, checkpoint SFX pre-warming, and live **Performance Monitor HUD**
* Genuinely the biggest pain in the ass with this mod so far

## v0.1.35
* Fixed **Softbody Icons** physics staying locked to the cube's local bottom when rotated 90°, 180°, or 270° (now accounts for full `PlayerObject` + `m_mainLayer` rotation/flip transforms and restores GL blend state)
* Fixed **Optimize Objects & Particles** (`updateVisibility`) re-showing trigger-hidden decorations and using un-transformed camera bounds, resolving random full-screen white/black flashes on Windows and misplaced objects around Dash 70% on Android
* Fixed **Optimize Shaders** and **Optimize Decoration Triggers** by removing unsafe `ShaderLayer` FBO bypasses, restricting GLSL precision rewrites to mobile GLES shaders, preserving `updateOrientedBox()` for Area/Transform triggers, and resetting cached object states on `resetObject()`

## v0.1.36
* Added **Garage Icon Progress Bars** (`icon-progress-bars`) on locked icons, trails, ship fires, and animations, showing live progress for Stars, Moons, Coins, Demons, Diamonds, Shards, and Shop Orbs, plus clean fallback tags for Chests, Vaults, Gauntlets, Paths, Wraith, and the Tower
* Added **Interactive Profile Stat Popups** (`profile-level-popups`) making Star, Moon, and Demon counts on your profile—as well as difficulty breakdowns inside `StarInfoPopup` and `DemonInfoPopup`—clickable to browse beaten Classic & Platformer levels with difficulty filters, sorting, and batched server fetching
* Temporarily force-disabled and grayed out **Shader, Object, and Trigger Optimizations** in settings due to technical difficulties while keeping **Performance Monitor HUD** functional










