# Security

Do not commit Wi-Fi credentials, HTTP passwords, OTA passwords, Apple ID
credentials, private keys, tokens, generated accessory JSON, or local network
addresses.

The administration dashboard uses HTTP basic authentication and is intended
for a trusted LAN only. It must not be exposed directly to the internet.

If a secret was committed accidentally:

1. rotate the affected credential immediately;
2. remove it from the repository history;
3. reflash the device or erase the relevant preferences;
4. do not rely on deletion of the latest commit as remediation.

Report vulnerabilities privately through GitHub Security Advisories when the
repository is hosted on GitHub.
