This Plug-in was created largely by Google's AI guided by me.

Simply a dialogue between me and the AI in Google Chrome created a set of files to form this.

There were a number of rebuilds required due to coding mistakes by the AI.

Also the display appearance was tuned guided by my requirements once it worked.



My Home Assistant is running on a Pi 4 with 4Gb ram. This constrains the tessera compilation process considerably and I had to stop my most memory heavy add-on (studio code server) for some of the builds.



It obviously needs the Home Assistant to have data from your NMEA 2000 network.

I implemented the NMEA connection by reference to the great resources from . https://smartboatinnovations.com/



The information below is entirely from the AI !



Marine Wind Rose



A 16-direction, heading-up wind rose tile for Tessera designed for boats and marine dashboards.

The compass ring and historical wind petals rotate automatically with your boat's compass heading so 12 o'clock is always the bow, while keeping N / E / S / W oriented to true compass directions.



Features



• Heading-Up Compass Rotation: Continuously rotates the compass ring, historical petals, and live wind arrow relative to your boat's heading (0°–360°).

• 16-Sector Stacked Wind Rose: Aggregates rolling wind history (15–120 minutes, default 60 minutes) into 22.5° sectors, stacked radially by wind speed in knots (kn):

&#x09;• 0–5 kn: Sky Blue

&#x09;• 5–10 kn: Green

&#x09;• 10–15 kn: Yellow

&#x09;• 15–20 kn: Orange

&#x09;• 20+ kn: Red

• Live Wind Pointer \& Bow Marker: Displays a fixed bow indicator at 12 o'clock and a live directional pointer arrow showing where the wind is currently coming from.

• Four Corner Telemetry Readouts:

&#x09;• Top Left: Current wind speed (kn)

&#x09;• Top Right: True wind direction (° T)

&#x09;• Bottom Left: Boat compass heading (HDG °)

&#x09;• Bottom Right: Relative wind angle to Port or Starboard (° P / ° S)

• Adaptive Theme Support: Renders on a transparent ARGB8888 LVGL canvas so it blends cleanly with both light and dark Tessera themes.



Requirements



• Three Home Assistant sensor entities providing numeric values:

&#x09;1. Wind Direction in degrees (0–360°)

&#x09;2. Wind Speed in knots (kn)

&#x09;3. Boat Heading in degrees (0–360°)

• Recommended tile size: 3x3 or 4x4 (supports 2x2 up to 4x4).



Set Up



1\. Copy the wind\_rose folder into your Home Assistant config/tessera-plugins/ directory (or install via Plugins → Add with a link in Tessera).

2\. Enable Marine Wind Rose on your screen in Tessera and build/flash the firmware.

3\. Open your screen's Layout editor and place the Marine Wind Rose tile from the Plugins group.

4\. In the tile's Inspector, select your three Home Assistant sensors:

&#x09;• Wind Direction Sensor (e.g., sensor.actual\_wind\_direction)

&#x09;• Wind Speed Sensor (e.g., sensor.nmea2000\_monitor\_130306\_wind\_speed\_knots)

&#x09;• Boat Heading Sensor (e.g., sensor.nmea2000\_monitor\_127250\_heading\_degrees)

5\. Optionally adjust History Duration (15 to 120 minutes; defaults to 60 min).



How It Works



• Samples wind direction and speed every 10 seconds into an on-device circular buffer (up to 720 samples).

• Concentric rings mark 25%, 50%, 75%, and 100% relative to the dominant wind sector in the active time window.

• Runs entirely locally on your ESP32 screen using Home Assistant entity state updates—no external internet access required.



Privacy



This plugin reads only the three Home Assistant sensor entities you assign in the tile inspector and transmits no data outside your Home Assistant network.

