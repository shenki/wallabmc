#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
# SPDX-License-Identifier: Apache-2.0
"""Sign MCUboot images with a key that imgtool can't read from a file.

A stand-in for MCUboot's imgtool.py, for signing keys held in a YubiKey, the
macOS Secure Enclave or any other keystore. Give it to the build with
-DIMGTOOL=/path/to/imgtool-keystore.py and set
SB_CONFIG_BOOT_SIGNATURE_KEY_FILE to a PEM file holding only the public key.
See docs/firmware-signing.md.

The build runs "imgtool sign --key <file> ...". When <file> holds a public
key this script instead:

 1. has imgtool write out the SHA-256 digest that is to be signed,
 2. runs the command in WALLABMC_SIGN_CMD to sign that digest,
 3. checks the signature against the public key,
 4. has imgtool build the image around that signature.

Everything else is passed to imgtool unchanged, including "sign" with a
private key file.

WALLABMC_SIGN_CMD is a shell command. In it, {digest} is replaced with the
path of a file holding the 32 byte digest and {sig} with the path of the
file the command must write the signature to. The signature is ECDSA P-256
over the digest as it is, without hashing it again, either DER encoded or
as the 64 raw bytes of r and s.

WALLABMC_IMGTOOL names the real imgtool.py. The default is the one in the
MCUboot module of the west workspace that ZEPHYR_BASE belongs to.
"""

import base64
import hashlib
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import (
    Prehashed,
    decode_dss_signature,
    encode_dss_signature,
)

ME = Path(__file__).name

# "imgtool sign" options that take no value. All its other options take one
# value, except the two custom TLV options, which take two.
SIGN_FLAGS = {
    "--non-bootable", "--save-enctlv", "-c", "--clear", "--overwrite-only",
    "--confirm", "--test", "--pad", "--pad-header", "--pad-sig", "--pure",
    "--help",
}
SIGN_TWO_VALUES = {"--custom-tlv", "--custom-tlv-file"}

# These change the padding after the image or mark the trailer. They don't
# change what is signed, and must not be applied to the digest file.
TRAILER_FLAGS = {"--pad", "--confirm", "--test"}


def die(msg):
    sys.exit(f"{ME}: {msg}")


def real_imgtool():
    path = os.environ.get("WALLABMC_IMGTOOL")
    if path:
        return path
    base = os.environ.get("ZEPHYR_BASE")
    if base:
        candidate = Path(base).parent / "bootloader/mcuboot/scripts/imgtool.py"
        if candidate.is_file():
            return str(candidate)
    die("can't find MCUboot's imgtool.py. Set WALLABMC_IMGTOOL to its path.")


def imgtool(args, **kwargs):
    return subprocess.run([sys.executable, real_imgtool(), *args], check=False,
                          **kwargs)


def split_sign_args(args):
    """Split the arguments of "imgtool sign" into a list of options, each a
    list of the option and its values, and the positional arguments."""
    options = []
    positional = []
    i = 0
    while i < len(args):
        arg = args[i]
        if arg == "--":
            positional += args[i + 1:]
            break
        if not arg.startswith("-") or arg == "-":
            positional.append(arg)
            i += 1
        elif arg.startswith("--") and "=" in arg:
            name, value = arg.split("=", 1)
            options.append([name, value])
            i += 1
        else:
            count = 0 if arg in SIGN_FLAGS else 2 if arg in SIGN_TWO_VALUES else 1
            options.append(args[i:i + 1 + count])
            i += 1 + count
    return options, positional


def load_public_key(path):
    """Return the public key in a PEM file, or None if the file holds a
    private key or isn't one this script handles."""
    try:
        data = Path(path).read_bytes()
    except OSError:
        return None
    if b"PRIVATE KEY" in data:
        return None
    try:
        return serialization.load_pem_public_key(data)
    except ValueError:
        return None


def to_der(sig):
    """Return an ECDSA P-256 signature DER encoded, as MCUboot expects it."""
    try:
        decode_dss_signature(sig)
        return sig
    except ValueError:
        pass
    if len(sig) == 64:
        return encode_dss_signature(int.from_bytes(sig[:32], "big"),
                                    int.from_bytes(sig[32:], "big"))
    die(f"the signing command wrote {len(sig)} bytes that are neither a DER "
        "encoded ECDSA signature nor 64 bytes of r and s.")


def verified(public_key, digest, sig):
    try:
        public_key.verify(sig, digest, ec.ECDSA(Prehashed(hashes.SHA256())))
        return True
    except InvalidSignature:
        return False


def run_sign_cmd(digest, workdir):
    template = os.environ.get("WALLABMC_SIGN_CMD")
    if not template:
        die("the signing key file holds a public key, so the signature has "
            "to come from a keystore, but WALLABMC_SIGN_CMD isn't set. "
            "See docs/firmware-signing.md.")
    if "{digest}" not in template or "{sig}" not in template:
        die("WALLABMC_SIGN_CMD must contain both {digest} and {sig}.")

    digest_file = workdir / "digest.bin"
    sig_file = workdir / "signature"
    digest_file.write_bytes(digest)
    cmd = (template.replace("{digest}", shlex.quote(str(digest_file)))
                   .replace("{sig}", shlex.quote(str(sig_file))))

    print(f"{ME}: signing digest {digest.hex()} with the keystore",
          file=sys.stderr, flush=True)
    # The command's own output goes to stderr, with any PIN or touch prompt.
    result = subprocess.run(cmd, shell=True, stdout=sys.stderr, check=False)
    if result.returncode != 0:
        die(f"the signing command failed with status {result.returncode}: {cmd}")
    if not sig_file.is_file() or sig_file.stat().st_size == 0:
        die(f"the signing command wrote no signature: {cmd}")
    return to_der(sig_file.read_bytes())


def keystore_sign(options, positional, key_path, public_key):
    if (not isinstance(public_key, ec.EllipticCurvePublicKey)
            or public_key.curve.name != "secp256r1"):
        die(f"{key_path} isn't an ECDSA P-256 public key, the only kind "
            "this script signs for.")

    names = {opt[0] for opt in options}
    for name, why in (
        ("--pure", "pure signatures are over the image, not its digest"),
        ("--boot-record", ("the boot record holds the key hash, which imgtool "
                           "only fills in once it has the signature")),
        ("--compression", "compressed images are signed twice"),
        ("--fix-sig", "the image already has a signature"),
        ("--vector-to-sign", "there is nothing to build an image from"),
        ("--sha", "only SHA-256 digests are supported"),
    ):
        if name in names:
            die(f"{name} can't be used with a keystore key: {why}.")
    if len(positional) != 2:
        die("expected one input and one output file, got: "
            + " ".join(positional))
    infile, outfile = positional

    key_names = {"-k", "--key"}
    common = [a for opt in options if opt[0] not in key_names for a in opt]

    with tempfile.TemporaryDirectory(prefix="imgtool-keystore-") as tmp:
        tmp = Path(tmp)

        # Step 1. The digest covers the header, the image and the protected
        # TLVs, none of which depend on the key.
        digest_out = tmp / "to-sign.bin"
        vector_args = [a for opt in options
                       if opt[0] not in key_names | TRAILER_FLAGS for a in opt]
        result = imgtool(["sign", *vector_args, "--vector-to-sign", "digest",
                          infile, str(digest_out)], stdout=subprocess.DEVNULL)
        if result.returncode != 0:
            die("imgtool failed to produce the digest to sign.")
        digest = digest_out.read_bytes()
        if len(digest) != 32:
            die(f"imgtool wrote a {len(digest)} byte digest, expected 32.")

        # Steps 2 and 3. The build signs the same image more than once, for
        # the .bin, the .hex and the confirmed variants. They have the same
        # digest, so ask the keystore once and keep the signature beside
        # the output file. A signature is no secret.
        pub_der = public_key.public_bytes(
            serialization.Encoding.DER,
            serialization.PublicFormat.SubjectPublicKeyInfo)
        tag = hashlib.sha256(pub_der + digest).hexdigest()[:16]
        cache = Path(outfile).resolve().with_name(f"imgtool-keystore.{tag}.sig")
        sig = None
        if cache.is_file():
            sig = cache.read_bytes()
            if not verified(public_key, digest, sig):
                sig = None
        if sig is None:
            sig = run_sign_cmd(digest, tmp)
            if not verified(public_key, digest, sig):
                die("the signature from the signing command doesn't verify "
                    f"with the public key in {key_path}. Is that the public "
                    "key of the keystore key, and does the command sign the "
                    "digest without hashing it again?")
            for old in cache.parent.glob("imgtool-keystore.*.sig"):
                old.unlink()
            cache.write_bytes(sig)

        # Step 4.
        sig_b64 = tmp / "signature.b64"
        sig_b64.write_bytes(base64.b64encode(sig))
        result = imgtool(["sign", *common, "--fix-sig", str(sig_b64),
                          "--fix-sig-pubkey", key_path, infile, outfile])
        return result.returncode


def main():
    args = sys.argv[1:]
    if args and args[0] == "sign":
        options, positional = split_sign_args(args[1:])
        key_paths = [opt[1] for opt in options
                     if opt[0] in ("-k", "--key") and len(opt) > 1]
        if key_paths:
            public_key = load_public_key(key_paths[-1])
            if public_key is not None:
                return keystore_sign(options, positional, key_paths[-1],
                                     public_key)
    return imgtool(args).returncode


if __name__ == "__main__":
    sys.exit(main())
