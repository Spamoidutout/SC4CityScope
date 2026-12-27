CityScope 1.1.0
===============

CityScope shows the neighboring cities around the city you play, in high
definition, at every zoom of the game. It photographs the cities of your region
once (only the ones that changed afterwards) and draws them around your city,
so your city no longer floats in the void. Hover a neighbor with the query tool
to see its name, click it to go there. It can also build an html map of the
whole region.

SimCity 4 Deluxe / Rush Hour, version 1.1.641, Windows only.

As with any plugin, keeping a backup of your region is good practice.
Feedback is very welcome (see the end).


Please be patient
-----------------
While CityScope opens cities for its photos, a loading screen covers the game
("Preparing your region"); the cities may still show for a moment while they
load. The game's sounds and music are off meanwhile, and back as you set them
at the end (your audio settings are not changed). Photographing a whole region
is long: just let it run, without touching the game. Esc stops cleanly after
the current city. In CityScope.ini, LoadingScreen=0 removes the loading screen
and MuteDuringPhotos=0 keeps the sound.
SimCity 4 also runs on modest machines: on those, computing the cities can take
a while.


Installing
----------
Copy these three files into "Documents\SimCity 4\Plugins":
  - CityScope.dll          the plugin
  - CityScope.ini          its settings (every one is explained inside)
  - CityScope.dat          its windows: change of city, loading screen, the
                           CityScope button and its menu

The CityScope button is at the bottom right of the region view (see "The
CityScope button and its menu"). The game's own buttons are left alone, and no
game file is replaced.
Updating from an earlier version: delete CityScope_Windows.dat from Plugins
(CityScope.dat replaces it; while it is there, its old windows are used, and
the log says so), and z_CityScope_Button_FullScreen.dat if it is still there.

CityScope writes its pictures to "Documents\SimCity 4\CityScope" (they can take
several GB on a large region) and its log to CityScope.log, next to the DLL.
Each region has its own folder there, ...\CityScope\<region>\: the photos and
html map of each zoom (zoom<z>_res<r>\, and zoom<z>_rot<n>_res<r>\ for the other
view rotations), the maps of single cities (cities\) and the region's
viewer.html. The folders of an earlier version (<region>_zoom..._res...,
<region>_cities) are moved into it the first time CityScope works on that
region; a folder whose name is already taken there stays where it is (the log
says so). The viewer.html files left inside the zoom folders can be deleted.
With TileFormat=jpg (the default) the city photos are stored in JPEG, their
transparency in a small .mask.png next to each; png keeps them lossless, several
times heavier. Photos already taken keep their format until they are redone.

To uninstall: remove the three files, and the CityScope folder if you want.


Getting started
---------------
  1. In the region view, click a city (its info window opens), then right click
     the CityScope button (bottom right). CityScope opens the neighbors of that
     city one by one, photographs them and goes back to the region. Nothing is
     saved into your cities during this. Esc stops after the current city.
     (The city itself is photographed when you leave it for a neighbor, or
     later with the cities around it: you will change it while you play it
     anyway.)
     The cities are photographed by day: CityScope opens them in "Day Only"
     for the photos, then puts your day/night setting back. In a city saved
     at night, the lights of its buildings are put out for the photos, as
     the game does when you choose "Day Only" in the city.
     During the photos, the game loads the models of the whole city at the
     zoom of the photo (by itself it does so only around what is on the
     screen), so that no building far from the view keeps another zoom.
     If the game runs short of memory (less than 400 MB left of what it
     can use), that city keeps the game's own loading; CityScope.log says
     so, and gives the game's memory peaks at the end of each render.
  2. Play the city: its neighbors are around it (in the default view rotation;
     see "The four view rotations" for the others). From zoom 3 on, the camera
     is kept near the city, so that you never see past the pictures (at zoom 3
     the neighbors are shown up to 1 km beyond the edge of your city).
  3. Later, the same right click only redoes the cities that changed.

Without a city selected, the right click works on the "Scope" of the ini (the
neighbors of the last city played, by default).


In a city: three views, and the memory
--------------------------------------
A right click on the mayor button switches between three views, in turn:
  - full view: the neighbors as photographed;
  - haze: the neighbors paler and bluish, to tell your city from them
    (NeighborHaze in CityScope.ini sets its strength);
  - CityScope off: the plain game (neighbors hidden, camera free).
Each city opens in full view. Switching to or from the haze loads the pictures
again (a few seconds).
SimCity 4 is a 32-bit game: it crashes when it runs out of memory, whatever
your computer has. To spare it, the neighbors are kept up to 1 km beyond your
city at zoom 3, their textures are compressed when the graphics driver takes
them (an eighth of the memory), the empty parts of their pictures are left out,
and no picture is loaded while less than 400 MB is left to the game
(CityScope.log says what was left out). Every zoom is kept in memory, so
changing zoom is instant; NeighborShownZoomOnly=1 keeps only the zoom on screen
(less memory, a short wait when the view changes zoom). See
NeighborShownZoomOnly, NeighborDistanceZoom3, NeighborTextures and
NeighborMemoryFloor in CityScope.ini.


The CityScope button and its menu
---------------------------------
Bottom right of the region view. Right click: the neighbors of the selected
city (as above). Left click: the menu opens (a second left click closes it).
Its icons, from left to right:
  City         neighbors of the selected city (same as the right click)
  Map          update the region: the cities changed since their last photo,
               as usual (lower resolution for the cities without connections)
  Filled map   full render (see "Full region render")
  Browser      open the html map of the region in your web browser (greyed
               until the region has a finished html map)
  Gear         view rotations: N = the south view only, 4 = the four views; a
               click switches (written to CityScope.ini, see "The four view
               rotations")
Each icon has a tooltip. While CityScope works (photos, html map) the icons are
greyed, except the gear (a click on it then changes nothing). The Ctrl+X
commands still work.


Full region render
------------------
To photograph the whole region and build its html maps in one go, click the
filled map in the CityScope menu, or type Ctrl+X "CityScope full" in the region
view. Every city is photographed at the
zooms of "Zoom" in CityScope.ini, at full resolution, and whole at zoom 4 (in
the game only the edge of each city is needed there); then the html map of
each zoom is assembled. Nothing to change in the ini. The cities already up to
date are skipped, so a second "CityScope full" is much quicker.
Open viewer.html in Documents\SimCity 4\CityScope\<region>\ (see "The html map
viewer").
Plan time and disk space: each city is really opened by the game, and zoom 4
takes several GB for a large region. Esc stops after the current city (no map
is assembled then).


Html map of one city
--------------------
In the region view, click on a city (its info window opens), then type
Ctrl+X "CityScope city". That city alone is photographed where needed (whole
at zoom 4, at full resolution; its neighbors are not touched), then one html
map per zoom of "Zoom" is assembled in
Documents\SimCity 4\CityScope\<region>\cities\<city>_<x>_<z>_zoom<z>_res<r>\
(open viewer.html there). "CityScope city 4" for zoom 4 only.
It uses the same pictures as the neighbors and the region map: a city already
photographed whole and up to date is not photographed again. The map is a
snapshot: type the command again after changing the city.


Html map at zoom 5 (the closest zoom)
-------------------------------------
Zoom 5 is photographed for the html maps only, with Ctrl+X in the region view:
"CityScope full 5" for the whole region ("CityScope full 4+5" for both zooms in
one go), "CityScope city 5" for the selected city. Every city is photographed
whole at zoom 5, at full resolution; the cities already up to date are skipped.
"CityScope map 5" assembles that map again from its pictures. In the region
viewer, choose Zoom 5.
In the game nothing changes: the neighbors at zooms 5 and 6 still show the zoom
4 pictures enlarged (Zoom5FromZoom4), and a 5 in the setting "Zoom" is left
out. "CityScope full 5" photographs zoom 5 only: for the neighbors in the game
(zooms 1 to 4), use "CityScope full" (without a number) or the right click.
Zoom 5 has 4 times the pixels of zoom 4: plan about 4 times its photo time and
its disk space (tens of GB for a large region).


The four view rotations (for the very patient)
----------------------------------------------
By default CityScope photographs the default view rotation only: in the other
rotations the neighbors are hidden. Ctrl+X "CityScope rotations all" (or
Rotations=1+2+3+4 in CityScope.ini) makes every photo in the four rotations:
then the neighbors are shown whichever way you turn the view, and the camera is
kept near the city in each of them. 1 is the default view, 2 to 4 are the
three others; "CityScope rotations 1" goes back to the default view only, and
a list such as 1+3 also works (1 is always included).
Each city is still opened once; it is then photographed in each rotation, the
game's view turned and its models loaded every time: count up to four times the
photo time and the disk space. Turning the view in a city loads the pictures of
that rotation: the zoom on the screen at once, the other zooms just after, one
at a time (a few short pauses).
The html maps ("CityScope map", "full", "city") are made for each rotation of
the setting: one more folder per rotation, zoom<z>_rot<n>_res<r>\ (n = 2 to 4;
the default view keeps its folder). The region's viewer.html shows them all
(Rotation buttons); each city map has its own folder and viewer.html.
Assembling them takes up to four times as long too.


The html map viewer
-------------------
viewer.html opens in your web browser (no internet needed). Wheel: zoom; drag:
move; double-click: zoom in; 0: fit the whole map. Hover a city to see its name.
  Zoom, Rotation    (region viewer) the html maps of the region: the place at
                    the centre of the screen stays there when you switch
  Names             the names of the cities
  Outlines          hover: the city under the mouse; all: every city; off: none,
                    not even under the mouse
The address keeps the map shown (for example viewer.html#zoom4-rot2), to
bookmark it. A city map's viewer.html shows that map only.


Region thumbnails
-----------------
After changing a mod that changes how the land looks (water, rocks, snowy
peaks...), the game's own region thumbnails still show the old look until each
city is saved again. Ctrl+X "CityScope thumbnails" in the region view does it
for the whole region: every city is opened, saved by the game (which redraws
its thumbnail with your mods), then closed. No photo is taken and CityScope
writes nothing in the city files itself: it is only the game's normal save,
as if you opened and saved each city by hand (the simulation stays paused).
This one DOES save every city of the region: make a copy of the region first.
A few seconds per city; Esc stops after the current city.


Commands (Ctrl+X, then type)
----------------------------
Region view:
  CityScope                 the neighbors of the selected city, or the Scope
  CityScope all             the whole region (long!)
  CityScope neighbors       the neighbors of the last city played
  CityScope all 2+3         a choice of zooms
  CityScope full            the whole region and its html maps (see above);
                            "CityScope full 2+3" for a choice of zooms,
                            "CityScope full 5" for zoom 5 (see above)
  CityScope city            html map of the selected city alone (see above);
                            "CityScope city 4" for a choice of zooms
  CityScope map             html map of the region, every zoom 1 to 4 that has
                            pictures ("CityScope map 5" for zoom 5)
                            (then open viewer.html in
                            Documents\SimCity 4\CityScope\<region>\)
  CityScope map 4           html map at zoom 4 only (street level). The cities
                            are first photographed whole at zoom 4 (in the game
                            only their edge is needed): long the first time,
                            several GB for a large region.
  CityScope thumbnails      every city opened and saved by the game, so that
                            the region thumbnails are redrawn (see above;
                            saves every city: copy the region first)
In a city:
  CityScope                 photographs the open city only
  CityScope off / on        switches CityScope off and on at once, to compare
                            with the plain game (not kept: each city opens
                            with CityScope on). The right click on the mayor
                            button goes round full view, haze and off.
  CityScope z4 u 300        camera limit at zoom 4, up side, 300 pixels, for
                            cities of this size (sides l u r d or all; zooms
                            z4 z5 z6); written to CityScope.ini at once.
  CityScope z4              shows the zoom 4 limits in the log
Anywhere:
  CityScope reload          reads CityScope.ini again without restarting the
                            game (Enabled and Neighbors still need a restart;
                            the log says so)
  CityScope reset           puts CityScope.ini back as shipped (yours is kept
                            as CityScope.ini.bak) and reads it again
  CityScope rotations all   photographs every city in the four view rotations
                            from now on (see above); "CityScope rotations 1":
                            the default view only; alone: shows the setting

In a city, with the query tool: hover a neighbor to see its name, click it to
go there. A window offers four choices:
  - Save and go: the city is saved, not photographed (the next CityScope
    traversal that covers it will).
  - Save, photograph and go: the city is saved, then photographed again if
    something was built or removed in it ("Going to ..." on the screen
    meanwhile). Not while an html map is being assembled (the window says
    so).
  - Go without saving: the changes since the last save are lost (no photo).
  - Cancel (or Esc): you stay.


Known issues
------------
  - Photographing many cities takes time: each city is really opened by the
    game. Start with one city and its neighbors (Getting started).
  - The other view rotations are an option (see "The four view rotations"):
    each one needs its own set of pictures and html maps, up to four times the
    time and the disk space.
  - Zoom 4 pictures are big: a large region needs a lot of disk space and memory,
    even more for the zoom 4 html map.
  - The camera limits of zooms 4, 5 and 6 can be tuned with Ctrl+X (see
    Commands).
  - Updating from an earlier version: the camera limits shipped now are wider,
    so the zoom 4 pictures of your cities are redone once (zoom 4 only), at the
    first right click on the CityScope button.
  - Zoom 6 (if your game has it) is untested.
  - Changing city without building anything skips the photo. Changes that add or
    remove nothing (terrain only, zoning on empty land, water) are not noticed:
    right click the CityScope button for those.
  - During a long save the log may say "Watchdog: the game has not responded",
    then that it responds again: that is not a freeze.
  - SimCity 4 sometimes stays in the Task Manager after quitting, with or
    without plugins. If it is still running 8 s after its last shutdown step,
    CityScope notes in CityScope.log where it is stuck and ends it, as the Task
    Manager would (ExitGuard in CityScope.ini; 0 = never).
  - A city changed after "CityScope full" or "CityScope map 4" is photographed
    again along its edge only at zoom 4: the zoom 4 html map shows a hole there
    until the next "CityScope full".
  - If the game seems unstable while CityScope photographs cities or builds an
    html map, set AllCores=0 in CityScope.ini: CityScope then uses only the
    processor cores the game is allowed, and please send the log.
  - The game froze once during development, cause unknown. If it happens to
    you, please send the log.
  - If another plugin already changes the game's region thumbnail code (or a
    second copy of CityScope is installed), CityScope stays inactive and says
    so in its log.
  - SCD3D11 (Direct3D 11 driver) with LiveShadows=on: the neighbors in front of
    the city no longer get the shadows of the played city painted on them.
    ReShade effects that use the depth (fog, depth of field, ambient occlusion)
    see those neighbors as far away as the empty ground around the city.


Source code and verification
----------------------------
CityScope is free software (GNU LGPL 2.1 or later). Its source code is on
GitHub: https://github.com/Spamoidutout/SC4CityScope
The release ZIP is built by GitHub itself from that source code, and attested
thanks to sc4-dll-actions by memo33. To check that a ZIP you downloaded is
exactly that build, use the GitHub command line (gh), all on one line:
  gh attestation verify CityScope-v1.1.0.zip --repo Spamoidutout/SC4CityScope
  --deny-self-hosted-runners --signer-repo memo33/sc4-dll-actions
  --signer-digest a2b19afc2acfaf78bc23191c019955022725e514
The attestations are also listed on
https://github.com/Spamoidutout/SC4CityScope/attestations

Feedback
--------
Please tell me what works and what does not, on the Simtropolis page of
CityScope. If something goes wrong, attach CityScope.log (next to the DLL,
in Plugins) and say what you were doing.
