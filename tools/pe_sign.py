#!/usr/bin/env python3
"""UEFI PE/COFF Authenticode signer and verifier for Arctian OS.

Uses ``sbsign`` / ``sbverify`` when available in PATH, and falls back to a
self-contained Python + ``openssl`` RFC 2315 PKCS#7 (Authenticode SHA-256)
implementation when ``sbsigntool`` is not installed.
"""
import argparse
import hashlib
import os
import shutil
import struct
import subprocess
import tempfile

WIN_CERT_REVISION_2_0 = 0x0200
WIN_CERT_TYPE_PKCS_SIGNED_DATA = 0x0002

OID_SHA256 = "2.16.840.1.101.3.4.2.1"
OID_SHA256_RSA = "1.2.840.113549.1.1.11"
OID_SIGNED_DATA = "1.2.840.113549.1.7.2"
OID_SPC_INDIRECT = "1.3.6.1.4.1.311.2.1.4"
OID_SPC_PE_IMAGE = "1.3.6.1.4.1.311.2.1.15"
OID_CONTENT_TYPE = "1.2.840.113549.1.9.3"
OID_MSG_DIGEST = "1.2.840.113549.1.9.4"


def _der_len(n: int) -> bytes:
    if n < 0x80:
        return bytes([n])
    b = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(b)]) + b


def _der_tlv(tag: int, val: bytes) -> bytes:
    return bytes([tag]) + _der_len(len(val)) + val


def _der_seq(*items: bytes) -> bytes:
    return _der_tlv(0x30, b"".join(items))


def _der_set(*items: bytes) -> bytes:
    return _der_tlv(0x31, b"".join(sorted(items)))


def _der_oid(oid_str: str) -> bytes:
    parts = [int(x) for x in oid_str.split(".")]
    out = bytearray([40 * parts[0] + parts[1]])
    for p in parts[2:]:
        if p == 0:
            out.append(0)
            continue
        enc = []
        while p:
            enc.append(p & 0x7F)
            p >>= 7
        for v in reversed(enc[1:]):
            out.append(v | 0x80)
        out.append(enc[0])
    return _der_tlv(0x06, bytes(out))


def _der_int(n: int) -> bytes:
    if n == 0:
        return _der_tlv(0x02, b"\x00")
    b = n.to_bytes((n.bit_length() + 7) // 8, "big")
    if b[0] & 0x80:
        b = b"\x00" + b
    return _der_tlv(0x02, b)


def _parse_der_tlv(buf: bytes, off: int = 0):
    tag = buf[off]
    l0 = buf[off + 1]
    if l0 < 0x80:
        return tag, off + 2, off + 2 + l0
    nbytes = l0 & 0x7F
    length = int.from_bytes(buf[off + 2 : off + 2 + nbytes], "big")
    return tag, off + 2 + nbytes, off + 2 + nbytes + length


def _parse_der_children(buf: bytes, start: int, end: int):
    children = []
    pos = start
    while pos < end:
        tag, vs, ve = _parse_der_tlv(buf, pos)
        children.append((tag, pos, vs, ve))
        pos = ve
    return children


def _extract_issuer_and_serial(cert_der: bytes):
    _, s, _ = _parse_der_tlv(cert_der, 0)
    _, ts, _ = _parse_der_tlv(cert_der, s)
    pos = ts
    if cert_der[pos] == 0xA0:
        _, _, pos = _parse_der_tlv(cert_der, pos)
    _, _, ser_e = _parse_der_tlv(cert_der, pos)
    serial_tlv = cert_der[pos:ser_e]
    pos = ser_e
    _, _, pos = _parse_der_tlv(cert_der, pos)
    _, _, iss_e = _parse_der_tlv(cert_der, pos)
    issuer_tlv = cert_der[pos:iss_e]
    return issuer_tlv, serial_tlv


def _pem_to_der(cert_path: str) -> bytes:
    with open(cert_path, "rb") as f:
        raw = f.read()
    if b"-----BEGIN CERTIFICATE-----" not in raw:
        return raw
    r = subprocess.run(
        ["openssl", "x509", "-in", cert_path, "-outform", "DER"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=True,
    )
    return r.stdout


def _pe_checksum(buf: bytes, csum_off: int) -> int:
    s = 0
    n = len(buf)
    i = 0
    while i + 1 < n:
        if i == csum_off or i == csum_off + 2:
            i += 2
            continue
        s += buf[i] | (buf[i + 1] << 8)
        s = (s & 0xFFFF) + (s >> 16)
        i += 2
    if i < n:
        s += buf[i]
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return (s + n) & 0xFFFFFFFF


def _pe_layout(data: bytes):
    if len(data) < 0x40 or data[:2] != b"MZ":
        raise ValueError("Not a valid MZ/PE file")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe : pe + 4] != b"PE\x00\x00":
        raise ValueError("Missing PE signature")
    _, nsec, _, _, _, opt_sz, _ = struct.unpack_from("<HHIIIHH", data, pe + 4)
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x020B:
        raise ValueError(f"Unsupported PE magic 0x{magic:04x} (expected PE32+ 0x020b)")
    csum_off = opt + 64
    sz_hdrs = struct.unpack_from("<I", data, opt + 60)[0]
    num_rva = struct.unpack_from("<I", data, opt + 108)[0]
    if num_rva <= 4:
        raise ValueError("PE has no Security DataDirectory entry")
    secdir_off = opt + 112 + 4 * 8
    cert_off, cert_sz = struct.unpack_from("<II", data, secdir_off)
    return {
        "nsec": nsec,
        "opt": opt,
        "opt_sz": opt_sz,
        "csum_off": csum_off,
        "sz_hdrs": sz_hdrs,
        "secdir_off": secdir_off,
        "cert_off": cert_off,
        "cert_sz": cert_sz,
    }


def _pe_authenticode_digest(data: bytes, pad_body: bool = False):
    info = _pe_layout(data)
    body_end = info["cert_off"] if (info["cert_off"] and info["cert_sz"]) else len(data)
    body = bytearray(data[:body_end])
    if pad_body:
        while len(body) % 8 != 0:
            body.append(0)
    csum_off = info["csum_off"]
    secdir_off = info["secdir_off"]
    sz_hdrs = info["sz_hdrs"]

    h = hashlib.sha256()
    h.update(body[0:csum_off])
    h.update(body[csum_off + 4 : secdir_off])
    h.update(body[secdir_off + 8 : sz_hdrs])

    sec_off = info["opt"] + info["opt_sz"]
    secs = []
    for i in range(info["nsec"]):
        rsz, rptr = struct.unpack_from("<II", body, sec_off + i * 40 + 16)
        if rsz:
            secs.append((rptr, rsz))
    secs.sort()
    hashed = sz_hdrs
    for rptr, rsz in secs:
        h.update(body[rptr : rptr + rsz])
        hashed = rptr + rsz
    if len(body) > hashed:
        h.update(body[hashed:])
    return h.digest(), body, info


def _build_pkcs7_authenticode(digest: bytes, key_path: str, cert_der: bytes) -> bytes:
    issuer_tlv, serial_tlv = _extract_issuer_and_serial(cert_der)
    alg_sha256 = _der_seq(_der_oid(OID_SHA256), b"\x05\x00")
    alg_sha256_rsa = _der_seq(_der_oid(OID_SHA256_RSA), b"\x05\x00")

    spc_link = _der_tlv(0xA2, _der_tlv(0x80, b""))
    spc_pe_image = _der_seq(_der_tlv(0x03, b"\x00"), _der_tlv(0xA0, spc_link))
    spc_attr_val = _der_seq(_der_oid(OID_SPC_PE_IMAGE), spc_pe_image)
    digest_info = _der_seq(alg_sha256, _der_tlv(0x04, digest))

    spc_indirect_inner = spc_attr_val + digest_info
    spc_indirect_seq = _der_seq(spc_attr_val, digest_info)
    md = hashlib.sha256(spc_indirect_inner).digest()

    attr_ct = _der_seq(_der_oid(OID_CONTENT_TYPE), _der_set(_der_oid(OID_SPC_INDIRECT)))
    attr_md = _der_seq(_der_oid(OID_MSG_DIGEST), _der_set(_der_tlv(0x04, md)))
    signed_attrs_set = _der_set(attr_ct, attr_md)
    _, s_start, s_end = _parse_der_tlv(signed_attrs_set, 0)
    signed_attrs_imp = _der_tlv(0xA0, signed_attrs_set[s_start:s_end])

    sig_proc = subprocess.run(
        ["openssl", "dgst", "-sha256", "-sign", key_path],
        input=signed_attrs_set,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=True,
    )
    signer_info = _der_seq(
        _der_int(1),
        _der_seq(issuer_tlv, serial_tlv),
        alg_sha256,
        signed_attrs_imp,
        alg_sha256_rsa,
        _der_tlv(0x04, sig_proc.stdout),
    )
    encap = _der_seq(_der_oid(OID_SPC_INDIRECT), _der_tlv(0xA0, spc_indirect_seq))
    signed_data = _der_seq(
        _der_int(1),
        _der_set(alg_sha256),
        encap,
        _der_tlv(0xA0, cert_der),
        _der_set(signer_info),
    )
    return _der_seq(_der_oid(OID_SIGNED_DATA), _der_tlv(0xA0, signed_data))


def sign_pe(in_path: str, out_path: str, key_path: str, cert_path: str) -> str:
    """Sign a PE/COFF image with UEFI Authenticode and return backend name."""
    sbsign = shutil.which("sbsign")
    if sbsign:
        tmp_out = out_path + ".sbsign.tmp"
        subprocess.run(
            [sbsign, "--key", key_path, "--cert", cert_path, "--output", tmp_out, in_path],
            check=True,
        )
        os.replace(tmp_out, out_path)
        return "sbsign"

    with open(in_path, "rb") as f:
        raw = f.read()
    digest, body, info = _pe_authenticode_digest(raw, pad_body=True)
    cert_der = _pem_to_der(cert_path)
    pkcs7 = _build_pkcs7_authenticode(digest, key_path, cert_der)

    out_buf = bytearray(body)
    cert_offset = len(out_buf)
    pad_len = (-len(pkcs7)) % 8
    dw_length = 8 + len(pkcs7) + pad_len
    win_cert = struct.pack("<IHH", dw_length, WIN_CERT_REVISION_2_0, WIN_CERT_TYPE_PKCS_SIGNED_DATA)
    out_buf.extend(win_cert)
    out_buf.extend(pkcs7)
    out_buf.extend(b"\x00" * pad_len)

    struct.pack_into("<II", out_buf, info["secdir_off"], cert_offset, dw_length)
    struct.pack_into("<I", out_buf, info["csum_off"], _pe_checksum(out_buf, info["csum_off"]))

    tmp_out = out_path + ".pesign.tmp"
    with open(tmp_out, "wb") as f:
        f.write(out_buf)
    os.replace(tmp_out, out_path)
    return "python+openssl"


def verify_pe(pe_path: str, cert_path: str = "") -> dict:
    """Verify PE/COFF Authenticode structure, checksum, digest, and RSA signature."""
    with open(pe_path, "rb") as f:
        data = f.read()

    pe_digest, _, info = _pe_authenticode_digest(data, pad_body=False)
    cert_off, cert_sz = info["cert_off"], info["cert_sz"]
    if not cert_off or not cert_sz:
        raise ValueError("PE has no Security Directory signature")
    if cert_off + cert_sz > len(data):
        raise ValueError("Security Directory extends past EOF")

    hdr_csum = struct.unpack_from("<I", data, info["csum_off"])[0]
    calc_csum = _pe_checksum(data, info["csum_off"])
    if hdr_csum != calc_csum:
        raise ValueError(f"PE CheckSum mismatch: header=0x{hdr_csum:08x} calc=0x{calc_csum:08x}")

    dw_len, w_rev, w_type = struct.unpack_from("<IHH", data, cert_off)
    if w_rev != WIN_CERT_REVISION_2_0 or w_type != WIN_CERT_TYPE_PKCS_SIGNED_DATA:
        raise ValueError(f"Unexpected WIN_CERTIFICATE header rev=0x{w_rev:x} type=0x{w_type:x}")

    pkcs7_raw = data[cert_off + 8 : cert_off + dw_len]
    _, ci_s, ci_e = _parse_der_tlv(pkcs7_raw, 0)
    ci_children = _parse_der_children(pkcs7_raw, ci_s, ci_e)
    _, _, sd_s, sd_e = _parse_der_children(pkcs7_raw, ci_children[1][2], ci_children[1][3])[0]
    sd_children = _parse_der_children(pkcs7_raw, sd_s, sd_e)

    # SignedData: version(0), digestAlgorithms(1), encapContentInfo(2), certs(3 optional), signerInfos(last)
    encap_tag, _, encap_s, encap_e = sd_children[2]
    if encap_tag != 0x30:
        raise ValueError("Invalid encapContentInfo")
    encap_children = _parse_der_children(pkcs7_raw, encap_s, encap_e)
    _, _, spc_s, spc_e = _parse_der_children(pkcs7_raw, encap_children[1][2], encap_children[1][3])[0]
    spc_bytes = pkcs7_raw[spc_s:spc_e]
    spc_children = _parse_der_children(pkcs7_raw, spc_s, spc_e)
    di_children = _parse_der_children(pkcs7_raw, spc_children[1][2], spc_children[1][3])
    embedded_pe_digest = pkcs7_raw[di_children[1][2] : di_children[1][3]]
    if embedded_pe_digest != pe_digest:
        raise ValueError(
            f"Authenticode PE digest mismatch: embedded={embedded_pe_digest.hex()} calc={pe_digest.hex()}"
        )

    embedded_cert_der = b""
    for tag, _, cs, ce in sd_children[3:-1]:
        if tag == 0xA0:
            c0 = _parse_der_children(pkcs7_raw, cs, ce)[0]
            embedded_cert_der = pkcs7_raw[c0[1] : c0[3]]
            break
    if not embedded_cert_der:
        raise ValueError("No embedded signer certificate in PKCS#7")

    if cert_path:
        expected_der = _pem_to_der(cert_path)
        if embedded_cert_der != expected_der:
            raise ValueError("Embedded certificate does not match expected --cert")

    si_set = sd_children[-1]
    si_seq = _parse_der_children(pkcs7_raw, si_set[2], si_set[3])[0]
    si_children = _parse_der_children(pkcs7_raw, si_seq[2], si_seq[3])

    signed_attrs_imp = None
    sig_bytes = None
    for idx, (tag, _, vs, ve) in enumerate(si_children):
        if tag == 0xA0:
            signed_attrs_imp = (vs, ve)
            sig_bytes = pkcs7_raw[si_children[idx + 2][2] : si_children[idx + 2][3]]
            break
    if signed_attrs_imp is None or sig_bytes is None:
        raise ValueError("Missing signedAttrs or signature in SignerInfo")

    attrs_children = _parse_der_children(pkcs7_raw, signed_attrs_imp[0], signed_attrs_imp[1])
    msg_digest_oid = _der_oid(OID_MSG_DIGEST)
    embedded_md = None
    for _, _, as_s, as_e in attrs_children:
        ac = _parse_der_children(pkcs7_raw, as_s, as_e)
        if pkcs7_raw[ac[0][1] : ac[0][3]] == msg_digest_oid:
            val_set = _parse_der_children(pkcs7_raw, ac[1][2], ac[1][3])[0]
            embedded_md = pkcs7_raw[val_set[2] : val_set[3]]
            break
    if embedded_md != hashlib.sha256(spc_bytes).digest():
        raise ValueError("PKCS#7 signedAttrs messageDigest mismatch")

    signed_attrs_set = _der_tlv(0x31, pkcs7_raw[signed_attrs_imp[0] : signed_attrs_imp[1]])
    with tempfile.TemporaryDirectory() as td:
        cert_tmp = os.path.join(td, "signer.der")
        pub_tmp = os.path.join(td, "signer.pub")
        sig_tmp = os.path.join(td, "sig.bin")
        with open(cert_tmp, "wb") as f:
            f.write(embedded_cert_der)
        with open(sig_tmp, "wb") as f:
            f.write(sig_bytes)
        pub_proc = subprocess.run(
            ["openssl", "x509", "-in", cert_tmp, "-inform", "DER", "-pubkey", "-noout"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )
        with open(pub_tmp, "wb") as f:
            f.write(pub_proc.stdout)
        subprocess.run(
            ["openssl", "dgst", "-sha256", "-verify", pub_tmp, "-signature", sig_tmp],
            input=signed_attrs_set,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )

    sbverify = shutil.which("sbverify")
    if sbverify and cert_path:
        subprocess.run([sbverify, "--cert", cert_path, pe_path], check=True)

    return {
        "file_size": len(data),
        "cert_offset": cert_off,
        "cert_size": cert_sz,
        "checksum": hdr_csum,
        "pe_sha256": pe_digest.hex(),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="UEFI PE/COFF Authenticode signer/verifier")
    ap.add_argument("--in", dest="in_path", required=True, help="Input PE/COFF file")
    ap.add_argument("--out", dest="out_path", help="Output signed PE/COFF file")
    ap.add_argument("--key", help="PEM private key path")
    ap.add_argument("--cert", default="", help="PEM/DER certificate path")
    ap.add_argument("--verify", action="store_true", help="Verify PE Authenticode signature")
    args = ap.parse_args()

    if args.verify and not args.out_path and not args.key:
        res = verify_pe(args.in_path, args.cert)
        print(
            f"  PE_SIG_OK: {args.in_path} ({res['file_size']} B, "
            f"cert@{res['cert_offset']}+{res['cert_size']}, sha256={res['pe_sha256'][:16]}...)"
        )
        return 0

    if not args.key or not args.cert:
        ap.error("--key and --cert are required for signing")
    out_path = args.out_path or args.in_path
    backend = sign_pe(args.in_path, out_path, args.key, args.cert)
    res = verify_pe(out_path, args.cert)
    print(
        f"  Signed ({backend}): {out_path} ({res['file_size']} B, "
        f"cert@{res['cert_offset']}+{res['cert_size']}, sha256={res['pe_sha256'][:16]}...)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
