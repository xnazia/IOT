# Set up the Raspberry Pi

Every device provided has a label with a number.

For the Raspberry Pi Zero W, the lecturer specified:


<div align="center">
  <img
    src="img/instructions_lec.png"
    height="300"
    style="width: auto; object-fit: contain;"
    alt="Instruction from lecturer"
  />

  <p><strong>Instruction From Lecturer</strong></p>
</div>

**Step 1 - Setting Up the Hotspot WIFI (🚨🚨🚨---CRITICAL---🚨🚨🚨)**

Maintain the below naming of the WIFI as the hotspot:
```
- WiFi SSID: EEES34-IOT
- WiFi Password: @hsluIOT2019
````

- Rename your personal hotspot to `EEES34-IOT`
- Change the password to your personal hotspot to `@hsluIOT2019`

This will avoid conflicting configurations and maintain the lecturer's implementation structure.

_Step by Step Guide_
1. Open Settings on your phone.
2. Go to General.
3. Tap About.
4. Tap Name.
5. Delete the current name.
6. Enter `EEES34-IOT`
7. Tap Done.

_Check your hotspot_
1. Go to Settings → Personal Hotspot.
2. Turn Allow Others to Join off and on again.
3. Check the Wi-Fi network list on your other device.

_Configure your iPhone hotspot_
1. Open Settings → Personal Hotspot.
2. Turn on Allow Others to Join.
3. Enable Maximize Compatibility (if available).
    * This enables 2.4 GHz compatibility on supported iPhones.
    * It may also improve compatibility with Raspberry Pi devices.
4. Set your Wi-Fi password to `@hsluIOT2019`
5. Your hotspot name should be `EEES34-IOT` and the password as `@hsluIOT2019`

_Turn on your Raspberry Pi_

1. Power on your Raspberry Pi.
2. Wait for it to boot.


_Connect your laptop_
1. Click the Wi-Fi icon on your laptop.
2. Find EEES34-IOT.
3. Select it.
4. Enter the new `EEES34-IOT` hotspot password which is `@hsluIOT2019`.
5. Click Join.

_Verify the connection_
Your laptop should show that it is connected to `EEES34-IOT`.

**Step 2 - Access the Raspberry Pi terminal**

- If you are working from your computer be in the `elephant-detection` project folder. 
- Open Terminal and connect using SSH:

```bash 
ssh iotlabpiY@raspberrypizerowY
```

Replace both occurrences of Y with the number on your particular device.

For example, Raspberry Pi Zero W is labelled 7:

```bash 
ssh iotlabpi7@raspberrypizerow7
```

If the hostname does not resolve, try adding .local:
```shell
ssh iotlabpi7@raspberrypizerow7.local
```

When prompted during logging into the Raspberry Pi Zero W to enter a password, enter the password below:
```bash
@iotlabRPI7
```

Successful log-in: the output looks like the output below:
- Note this is not a command to be executed

```text 
iotlabpi7@raspberrypizerow7:~ $
```


Once you have finished setting up, proceed to the [Implementation Guide](../../../gateway/implementation_guide.md) inside the `gateway` folder.









