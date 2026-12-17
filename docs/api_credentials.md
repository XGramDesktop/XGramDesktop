# Telegram API credentials

Register your own application at [my.telegram.org](https://core.telegram.org/api/obtaining_api_id). Pass the application's numeric ID and hash as local CMake options when configuring XGram.

~~~text
-DTDESKTOP_API_ID=YOUR_API_ID -DTDESKTOP_API_HASH=YOUR_API_HASH
~~~

Keep your values out of the source tree, build logs and commits. For local development you can use the upstream test configuration with `-DTDESKTOP_API_TEST=ON`.
