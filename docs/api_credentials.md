# Telegram API credentials

Register your application at [my.telegram.org/apps](https://my.telegram.org/apps). See [Telegram’s API ID guide](https://core.telegram.org/api/obtaining_api_id).

## Windows portable builds

The portable Windows build uses `-DXGRAM_LOCAL_API=ON`. Enter the numeric API ID and 32-character API hash of your application on first launch. XGram protects this configuration with Windows DPAPI for the current user and saves it in `xgram-api.dat` in the working directory. To change it, close XGram and hold Shift while starting it again. Keep the file private and enter the values again when moving to another computer.

## Build-time configuration

For a personal build you can also pass your credentials as local CMake options with `XGRAM_LOCAL_API` disabled.

~~~text
-DTDESKTOP_API_ID=YOUR_API_ID -DTDESKTOP_API_HASH=YOUR_API_HASH
~~~

Keep your values out of the source tree, build logs and commits. For local development you can use the upstream test configuration with `-DTDESKTOP_API_TEST=ON`.
