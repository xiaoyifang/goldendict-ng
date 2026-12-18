# HTTP Services

*Available since: the release that includes this page*

HTTP Services let GoldenDict talk to templated HTTP APIs directly - cloud TTS, online dictionary APIs, self-hosted inference services - without any external wrapper program. You configure the request shape in a form, and GoldenDict performs the request itself and renders the response as a dictionary article or an audio item.

Configure it in **Edit -> Dictionaries -> Sources -> HTTP Services**:

1. Click **Add...** (or select a row and click **Edit...**)
2. Fill in the fields below
3. Enable the entry with the checkbox in the list

## Fields

| Field | Description |
| --- | --- |
| Name | Display name shown in the dictionary list/bar |
| Type | How the response is interpreted: `Html`, `Plain Text` or `Audio` |
| Method | `GET` or `POST` |
| URL template | Request URL, supports placeholders |
| Request body template | Sent as the POST body (ignored for GET) |
| Headers | Extra request headers, one `Name: Value` pair per row |
| Parameters | User values referenced as `%P:key%` in the templates (API keys, voice names, regions ...) |

## Placeholders

| Placeholder | Expanded to |
| --- | --- |
| `%GDWORD%` | The query word. Percent-encoded when substituted into the URL template; verbatim in the body and headers |
| `%GDSEARCH%` | The text currently in the search bar |
| `%P:key%` | The value of the parameter named `key` from the parameters table |

## Response types

Only direct responses are supported - no JSON extraction or decoding:

- **Html**: response body is inserted into the article as-is
- **Plain Text**: response body is rendered as preformatted text
- **Audio**: response body must be raw audio bytes (ogg/mp3/wav ...). They are played through the built-in audio pipeline when you click the audio icon in the article

If a service wraps its payload in JSON (for example Google Cloud TTS returns base64 audio inside a JSON object), it cannot be configured here. Use [External Programs as Dict](howto/how%20to%20add%20a%20program%20as%20dictionary.md) for such cases.

## Example: Azure TTS (Audio)

| Field | Value |
| --- | --- |
| Type | `Audio` |
| Method | `POST` |
| URL template | `https://%P:region%.tts.speech.microsoft.com/cognitiveservices/v1` |
| Headers | `Ocp-Apim-Subscription-Key: %P:key%` <br> `Content-Type: application/ssml+xml` <br> `X-Microsoft-OutputFormat: audio-24khz-48kbitrate-mono-mp3` |
| Body | `<speak version='1.0' xml:lang='en-US'><voice name='%P:voice%'>%GDWORD%</voice></speak>` |
| Parameters | `region=eastus`, `key=<your key>`, `voice=en-US-LunaNeural` |

## Example: dictionary API (Html)

| Field | Value |
| --- | --- |
| Type | `Html` |
| Method | `GET` |
| URL template | `https://api.example.com/v1/entry/%GDWORD%` |
| Headers | `Authorization: Bearer %P:token%` |
| Parameters | `token=<your token>` |

## Notes

- Requests go through GoldenDict's network layer: system proxy and SSL settings apply automatically
- The requests are sent only when the word is actually looked up; nothing runs at startup
- Parameter values (including API keys) are stored in plain text inside `config.xml`, the same as other API-key based sources
- If the request fails or times out, the error is shown in the article area
