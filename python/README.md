# Onyx Python SDK

The SDK speaks to a running Onyx query server. Installing the SDK does not
start the server or install the GPU engine. It has no Python runtime
dependencies outside the standard library.

From the repository root, install the local SDK:

```sh
python -m venv .venv
.venv/bin/python -m pip install ./python
```

After starting the server separately, connect to its HTTP endpoint:

```python
from onyx import OnyxClient

client = OnyxClient(host="127.0.0.1", port=8080)
print(client.list_tables())
```

Point the client at your server's host and port if they differ. The SDK also
provides a lazy SQL builder and a separate socket-based stream producer.
