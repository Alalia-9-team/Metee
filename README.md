# Metee
Metee is a tracker for monitoring your own app activity statistics. It runs in the background and logs data to a local `.txt` file. The app has no extra features beyond counting and displaying the data for you in a readable format.

## Tracking
 Runs in the background and tracks which application is in focus, summing its active time.
  Counts time only during real activity: if the user has been idle for less than 60 seconds, or if audio is playing on the device.
   Stops accounting when the Windows session is locked and resumes after unlock.
    Skips desktop and shell service windows, as well as `lockapp.exe`.
     Takes the application's friendly name from `FileDescription` in the `.exe` version information, and if it is absent, from the file name without the extension.

## Storage
 Stores statistics locally in `%LOCALAPPDATA%\Metee\activity.txt` in UTF-8; on startup it loads the existing file, so history accumulates across runs.
  Correctly splits time across midnight between yesterday and today, with checks based on wall-clock time and active ticks.
   Saves the file via a temporary `.tmp` file and atomic replacement.

## UI
 Adds an icon to the system tray.
  Shows a window with today's statistics when the tray icon is clicked: date, total, and a list of applications with time; the text is monospaced and refreshes once per second while the window is open.

## Integration
 Configures autostart on first launch.

## Privacy
 Makes no network requests, collects no telemetry, and has no third-party integrations.
