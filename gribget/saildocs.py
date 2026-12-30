
#!/usr/bin/env python3
"""Send Saildocs RTOFS requests and retrieve GRIB attachments."""

import argparse
import email
import getpass
import imaplib
import os
import smtplib
import subprocess
from email.message import EmailMessage
from pathlib import Path

MAIL_USER = "rene.rigault@wanadoo.fr"
MAIL_ADDRESS = MAIL_USER
IMAP_USER = MAIL_USER

SMTP_SERVER = "smtp.orange.fr"
IMAP_SERVER = "imap.orange.fr"
SAILDOCS = "query@saildocs.com"

REQUEST = "send RTOFS:20N,65N,80W,10E|0.5,0.5|0,6..72|CURRENT"
GRIB_DIR = Path("/home/rr/rcube/currentgrib")

def grib_metadata(path):
    result = subprocess.run(
        ["grib_get", "-p", "edition,dataDate,dataTime,step,Ni,Nj,gridType,numberOfMissing", str(path)],
        capture_output=True, text=True, check=True
    )
    rows = [line.split() for line in result.stdout.splitlines() if line.strip()]
    if not rows or any(len(row) != 8 for row in rows):
        raise ValueError("Métadonnées GRIB invalides")
    return rows


def convert_grib(path):
    """Normalize RTOFS to GRIB2 simple packing before publication."""
    before = grib_metadata(path)
    editions = {row[0] for row in before}
    if editions == {"1"}:
        tools = Path.home() / "bin"
        # The NOAA script uses companion files relative to its working directory.
        output = path.with_name(path.name + ".grb2.part")
        try:
            subprocess.run(
                ["perl", str(tools / "grb1to2.pl"), "-packing", "s",
                 "-wgrib", str(tools / "wgrib"),
                 "-wgrib2", str(tools / "wgrib2"),
                 "-template", str(tools / "global_template.g2"),
                 "-o", str(output.resolve()), str(path.resolve())],
                cwd=tools, capture_output=True, text=True, check=True,
                timeout=300
            )
            after = grib_metadata(output)
            if sorted(row[1:] for row in before) != sorted(row[1:] for row in after):
                raise ValueError("Métadonnées modifiées pendant la conversion")
            validate_grib2(output)
            output.replace(path)
            print("Conversion RTOFS GRIB1 -> GRIB2 effectuée.")
        finally:
            output.unlink(missing_ok=True)
    elif editions != {"2"}:
        raise ValueError("Éditions GRIB non prises en charge")
    validate_grib2(path)


def validate_grib2(path):
    result = subprocess.run(
        ["grib_get", "-p", "edition,discipline,parameterCategory,parameterNumber,gridType,packingType,step", str(path)],
        capture_output=True, text=True, check=True
    )
    rows = [line.split() for line in result.stdout.splitlines() if line.strip()]
    expected = {(component, str(step)) for component in ("2", "3") for step in range(0, 73, 6)}
    if (len(rows) != len(expected) or
            any(len(row) != 7 or row[:3] != ["2", "10", "1"] or
                row[4:6] != ["regular_ll", "grid_simple"] for row in rows) or
            {(row[3], row[6]) for row in rows} != expected):
        raise ValueError("RTOFS GRIB2 incomplet ou format incompatible")

def password():
    path = Path.home() / ".config/mail/password"
    return path.read_text().strip()

def send(pwd):
    msg = EmailMessage()
    msg["From"] = MAIL_ADDRESS
    msg["To"] = SAILDOCS
    msg["Reply-To"] = MAIL_ADDRESS
    msg["Subject"] = "RTOFS currents"
    msg.set_content(REQUEST + "\n")

    with smtplib.SMTP_SSL(SMTP_SERVER, 465, timeout=30) as smtp:
        smtp.login(MAIL_USER, pwd)
        smtp.send_message(msg)

    print("Requête Saildocs envoyée.")


def fetch(pwd):
    GRIB_DIR.mkdir(parents=True, exist_ok=True)
    downloaded = 0

    def grid_size(path):
        """Return the number of grid points in the first GRIB message."""
        result = subprocess.run(
            ["grib_get", "-w", "count=1", "-p", "Ni,Nj", str(path)],
            capture_output=True, text=True, check=True
        )
        ni, nj = map(int, result.stdout.strip().split())
        return ni * nj

    with imaplib.IMAP4_SSL(IMAP_SERVER, 993) as imap:
        imap.login(IMAP_USER, pwd)

        status, _ = imap.select("INBOX")
        if status != "OK":
            raise RuntimeError("Impossible d'ouvrir INBOX")

        status, data = imap.uid("search", None, "UNSEEN")
        if status != "OK":
            raise RuntimeError("Recherche IMAP impossible")


        # Process newest messages first
        for uid in reversed(data[0].split()):
            status, data = imap.uid("fetch", uid, "(BODY.PEEK[])")
            if status != "OK":
                continue

            raw = next(
                (item[1] for item in data
                 if isinstance(item, tuple) and isinstance(item[1], bytes)),
                None
            )
            if raw is None:
                continue

            msg = email.message_from_bytes(raw)
            sender = email.utils.parseaddr(msg.get("From", ""))[1].lower()

            #print("UID :", uid.decode())
            #print("FROM :", sender)
            #print("SUBJECT :", msg.get("Subject"))

            if not sender.endswith("@saildocs.com"):
                continue

            grib_processed = False
            grib_failed = False

            for part in msg.walk():
                if part.is_multipart():
                    continue

                payload = part.get_payload(decode=True)
                if not payload or not payload.startswith(b"GRIB"):
                    continue

                filename = part.get_filename()
                if not filename:
                    filename = f"RTOFS_{uid.decode()}.grb"

                filename = Path(filename.replace("\\", "/")).name

                if not filename.lower().endswith((".grb", ".grib", ".grb2")):
                    filename += ".grb"

                temporary = GRIB_DIR / f".RTOFS_{uid.decode()}.part"
                temporary.write_bytes(payload)

                try:
                    # Read cycle directly from GRIB
                    result = subprocess.run(
                        [
                            "grib_get", "-w", "count=1",
                            "-p", "dataDate,dataTime",
                            str(temporary)
                        ],
                        capture_output=True, text=True, check=True
                    )

                    date, time = result.stdout.strip().split()
                    hour = int(time) // 100

                    target = GRIB_DIR / (
                        f"RTOFS_{date}_{hour:02d}Z_072.grb"
                    )

                    convert_grib(temporary)
                    new_size = grid_size(temporary)

                    if target.exists():
                        old_size = grid_size(target)

                        old_edition = grib_metadata(target)[0][0]
                        if new_size > old_size or (new_size == old_size and old_edition == "1"):
                            temporary.replace(target)
                            print(
                                f"GRIB remplacé : {target.name} "
                                f"({old_size} -> {new_size} points)"
                            )
                            downloaded += 1
                        else:
                            print(
                                f"Cycle déjà présent : {target.name} "
                                f"({old_size} points)"
                            )
                    else:
                        temporary.replace(target)
                        print(
                            f"GRIB disponible : {target.name} "
                            f"({new_size} points)"
                        )
                        downloaded += 1

                    grib_processed = True

                except (subprocess.SubprocessError, ValueError, OSError) as exc:
                    print(f"Erreur GRIB : {exc}")
                    if getattr(exc, "stderr", None):
                        print(exc.stderr)
                    grib_failed = True

                finally:
                    temporary.unlink(missing_ok=True)

            # Mark as read only after successful GRIB processing
            if grib_processed and not grib_failed:
                imap.uid("store", uid, "+FLAGS", r"(\Seen)")

        imap.logout()

    print(f"{downloaded} nouveau(x) fichier(s) GRIB.")

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("action", choices=["send", "fetch"])
    args = parser.parse_args()

    pwd = password()

    if args.action == "send":
        send(pwd)
    else:
        fetch(pwd)


if __name__ == "__main__":
    main()

