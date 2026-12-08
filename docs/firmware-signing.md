# Firmware signing keys

On boards that use MCUboot, the bootloader checks a signature on the
application before it starts it, and before it installs an image uploaded as
an [online firmware update](../README.md#online-firmware-updates).

The commands are run from the `wallabmc` directory of the workspace, as the
build commands in the board documentation are, with `nucleo_f767zi` as the
board.

## How signing works

- The signature is ECDSA P-256 over the SHA-256 digest of the image. The P550
  MCU build is the exception: its MCUboot doesn't check a signature, and
  nothing here applies to it.
- Ed25519 signatures are also supported, with
  `-DSB_CONFIG_BOOT_SIGNATURE_TYPE_ED25519=y` and a key generated with
  `-t ed25519`. They are quicker to check at boot, but MCUboot grows from
  about 24 KiB to 35 KiB, which doesn't fit the 32 KiB bootloader partition
  of the Nucleo F767ZI build.
- MCUboot is built with the public key inside it. It runs an application only
  if the application is signed with the matching private key. A bootloader
  that is already on a board keeps its key: only flashing MCUboot again
  changes it, and an online update doesn't do that.
- The key is named by `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE`. The build takes
  the public key for MCUboot from that file, and signs the application with
  the private key in it, making `build/wallabmc/zephyr/zephyr.signed.hex`
  and `zephyr.signed.bin`.
- With no key named, the build makes one, in
  `build/Kconfig/mcuboot-generated-ecdsa-p256.pem`, and says so:

      MCUboot is using a signing key generated for this build directory.

  That key lasts as long as the build directory. `west build -p`, or removing
  `build`, makes a new one. The application from the new build then doesn't
  start under a bootloader from the old one, which reports `Image in the
  primary slot is not valid!` on the console, and a board in the field
  refuses the new build as an update.

So a board that is to take updates needs a key that outlives the build
directory.

## A key file outside the build directory

Make the key once. Anywhere outside the workspace's build directories will
do, for example:

    (umask 077 && mkdir -p ~/.config/wallabmc &&
     python3 ../bootloader/mcuboot/scripts/imgtool.py keygen -t ecdsa-p256 -k ~/.config/wallabmc/signing-key.pem)

The `umask` makes the directory and the key readable only by you from the
moment they are created.

To carry on with the key a build directory already has, because boards are
running its bootloader, copy that one out instead, before the next pristine
build removes it:

    install -d -m 700 ~/.config/wallabmc
    install -m 600 build/Kconfig/mcuboot-generated-ecdsa-p256.pem ~/.config/wallabmc/signing-key.pem

Then name the key in each build, by its full path:

    west build -p --sysbuild -b nucleo_f767zi -- -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE='"/home/you/.config/wallabmc/signing-key.pem"'

- The path has to be absolute. `~` isn't expanded, and MCUboot and the
  application look for a relative path in different places.
- Both sets of quotes are needed: the inner pair is part of the value.
- Changing the key of an existing build directory needs a pristine build
  (`-p`), and MCUboot flashed again along with the application.

To have every build in the workspace use the key without naming it each
time, put the option in the workspace's west configuration. Here there are
three levels of quotes:

    west config build.cmake-args -- "-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE='\"/home/you/.config/wallabmc/signing-key.pem\"'"

`west config -d build.cmake-args` removes it again.

### Checking which key was used

The build prints the "generated for this build directory" notice only when
it is using a generated key. To check an image against a key:

    python3 ../bootloader/mcuboot/scripts/imgtool.py verify -k ~/.config/wallabmc/signing-key.pem build/wallabmc/zephyr/zephyr.signed.bin

This prints `Image was correctly validated`, or `No signature found for the
given key`.

### Looking after the key file

- Anyone who can read the file can sign firmware that your boards will run
  and accept as an update. It isn't encrypted.
- Keep a copy somewhere else. If the key is lost, boards running its
  bootloader can no longer be updated online: each needs a new MCUboot
  flashed over USB (JTAG/SWD or the embedded ST-Link programmer on Nucleo).
- Builds in CI use a generated key, which is thrown away with the build
  directory, so their images suit only a board flashed in full from the same
  run.

## A key in a YubiKey or the Secure Enclave

A key made inside a YubiKey or a Mac's Secure Enclave can't be read out of
it. The device signs when asked, after a PIN, a touch or a fingerprint.

`imgtool`, which the build signs with, only reads keys from files. So the
build is given two things in place of the key file:

- a file with just the public key, for `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE`.
  MCUboot needs nothing more.
- [`scripts/imgtool-keystore.py`](../scripts/imgtool-keystore.py) in place
  of `imgtool`, with `-DIMGTOOL=`. When the key file holds a public key it
  has `imgtool` write out the digest to sign, runs the command in the
  environment variable `WALLABMC_SIGN_CMD` to sign it, checks the signature
  against the public key, and has `imgtool` build the image around it.

`WALLABMC_SIGN_CMD` is a shell command in which `{digest}` stands for the
file holding the 32 byte digest and `{sig}` for the file the signature is to
be written to. The sections below give it for each device.

The build command is the same for both:

    west build -p --sysbuild -b nucleo_f767zi -- -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE='"/Users/you/.config/wallabmc/signing-pub.pem"' -DIMGTOOL=$PWD/scripts/imgtool-keystore.py

Near its end the build prints

    imgtool-keystore.py: signing digest c2d28de5... with the keystore

and waits for the device. It asks once for each build that changes the
application, whichever of `zephyr.signed.hex` and `zephyr.signed.bin` are
made. A build that fails here with `the signature ... doesn't verify with
the public key` has the public key of some other key.

Both options can go in `west config build.cmake-args`, as above, separated
by a space and with the full path of the script.

### Before relying on a device key

There is one copy of the key. If the YubiKey is lost or broken, or the Mac
is erased or replaced, nothing can sign for the boards that trust it.

MCUboot can be given more than one public key, and then accepts an image
signed with any of them. Make a second key, in another device or as a file
kept offline, and list its public key after the first:

    -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE='"/Users/you/.config/wallabmc/signing-pub.pem,/Users/you/.config/wallabmc/backup-pub.pem"'

- The first key signs the build. The others are only checked against, and
  must be files with just a public key.
- For a second key kept as a file, this writes out its public key:

      python3 ../bootloader/mcuboot/scripts/imgtool.py getpub -e pem -k backup-key.pem -o ~/.config/wallabmc/backup-pub.pem

- A second key adds about 100 bytes to MCUboot.
- The list is fixed when MCUboot is flashed. A key can't be added to a board
  in the field with an online update.

### YubiKey

This uses the YubiKey's PIV application, through `ykman` (YubiKey Manager),
`pkcs11-tool` from OpenSC and the PKCS#11 module from `yubico-piv-tool`. It
was tested with a YubiKey 5C Nano, firmware 5.2.7.

    brew install ykman opensc yubico-piv-tool

1. See what the PIV slots hold. Generating a key replaces whatever is in the
   slot, and there is no undo:

       ykman piv info

   With firmware older than 5.3 this lists only the slots that have a
   certificate, so a key with no certificate doesn't show.

2. Generate the key in slot 9c, "Digital Signature", writing its public key
   to a file. `ykman` asks for the management key; a new YubiKey has the
   default one.

       ykman piv keys generate --algorithm ECCP256 --touch-policy always 9c ~/.config/wallabmc/signing-pub.pem

   With this touch policy the YubiKey signs only when it is touched, so
   software that has learnt the PIN can't sign by itself. Slot 9c wants the
   PIN for every signature as well.

3. Change the PIN, PUK and management key if they are still the factory
   ones (`ykman piv access change-pin`, `change-puk`,
   `change-management-key`).

4. Set the signing command. `--id 02` is slot 9c, and the PIN is taken from
   the environment variable `YK_PIN`:

       export WALLABMC_SIGN_CMD='pkcs11-tool --module /opt/homebrew/lib/libykcs11.dylib --pin env:YK_PIN --sign --mechanism ECDSA --id 02 --input-file {digest} --output-file {sig}'

5. Put the PIN in that variable for this shell, without it being shown or
   kept in the shell history, and build as above:

       read -s YK_PIN
       export YK_PIN

   When the build reaches the signing step the YubiKey flashes, and waits
   about 15 seconds to be touched. If it isn't touched in time the build
   fails with `CKR_USER_NOT_LOGGED_IN`. Run `west build` again: it goes
   straight back to the signing step.

To try the key without a build, sign any 32 byte file. With `--login` in
place of `--pin env:YK_PIN`, `pkcs11-tool` asks for the PIN itself:

    head -c 32 /dev/urandom > test.digest
    pkcs11-tool --module /opt/homebrew/lib/libykcs11.dylib --login --sign --mechanism ECDSA --id 02 --input-file test.digest --output-file test.sig

`ykman piv keys export 9c ~/.config/wallabmc/signing-pub.pem` writes the
public key out again if the file is lost.

### macOS Secure Enclave

This needs a Mac with a Secure Enclave (Apple silicon, or an Intel Mac with
a T2 chip), the Xcode command line tools for `swift`, and a version of macOS
whose `sc_auth` has `create-ctk-identity`. It was tested on macOS 26.

1. Make the key. `-t bio` has every signature ask for Touch ID. macOS may
   ask for it now as well, and the command waits until it is given.

       sc_auth create-ctk-identity -l wallabmc-signing -k p-256 -t bio -N "WallaBMC firmware signing"

2. Write out its public key, with the helper script. It finds the key by the
   label given with `-l`:

       swift scripts/secure-enclave-sign.swift pubkey wallabmc-signing > ~/.config/wallabmc/signing-pub.pem

3. Set the signing command, with the full path of the script, and build as
   above:

       export WALLABMC_SIGN_CMD="swift $PWD/scripts/secure-enclave-sign.swift sign wallabmc-signing {digest} {sig}"

   The build stops with a Touch ID prompt from macOS.

`sc_auth list-ctk-identities` lists the keys, with the hash that
`sc_auth delete-ctk-identity -h <hash>` takes to remove one. The key belongs
to this Mac and this user account, and can't be moved to another.

### Other keystores

Anything that can sign a SHA-256 digest with a P-256 key can be used: write
a `WALLABMC_SIGN_CMD` for it. The command must sign the digest as it is,
without hashing it again, and write either a DER encoded signature or the 64
bytes of r and s. For a PKCS#11 module that is `pkcs11-tool --sign
--mechanism ECDSA`, as for the YubiKey.

## Signing an image by hand

The steps `imgtool-keystore.py` takes can be run one at a time, to sign an
image somewhere other than where it was built, or to sign a build again with
another key.

`imgtool sign` has to be given the options the build gave it, which differ
from board to board. They are in the build directory:

    grep -o 'imgtool.py sign [^&]*' build/wallabmc/build.ninja

For `nucleo_f767zi` they are `--version 0.0.0+0 --header-size 0x400
--slot-size 786432 --overwrite-only --align 1`, used below. The `--key`
option is left out.

1. Write out the digest to sign:

       python3 ../bootloader/mcuboot/scripts/imgtool.py sign --version 0.0.0+0 --header-size 0x400 --slot-size 786432 --overwrite-only --align 1 --vector-to-sign digest build/wallabmc/zephyr/zephyr.bin image.digest

2. Sign `image.digest` with the device, to a DER encoded signature, and
   encode that as base64. With the Secure Enclave key above:

       swift scripts/secure-enclave-sign.swift sign wallabmc-signing image.digest image.sig
       base64 -i image.sig -o image.sig.b64

3. Build the signed image with that signature and the public key:

       python3 ../bootloader/mcuboot/scripts/imgtool.py sign --version 0.0.0+0 --header-size 0x400 --slot-size 786432 --overwrite-only --align 1 --fix-sig image.sig.b64 --fix-sig-pubkey ~/.config/wallabmc/signing-pub.pem build/wallabmc/zephyr/zephyr.bin zephyr.signed.bin

`imgtool` doesn't check the signature in step 3. Check the result with
`imgtool.py verify`, as [above](#checking-which-key-was-used).

To sign a build again with a key that is a file, one command does it:

    python3 ../bootloader/mcuboot/scripts/imgtool.py sign --version 0.0.0+0 --header-size 0x400 --slot-size 786432 --overwrite-only --align 1 --key backup-key.pem build/wallabmc/zephyr/zephyr.bin zephyr.signed.bin
