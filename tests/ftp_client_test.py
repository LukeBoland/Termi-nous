# Runs the FTP client's tests (ftp_client_test.exe, from tests\ftp_client_test.cpp) against pyftpdlib
# (tests\ftp_test_server.py), once with TLS required and once with plain FTP. The TLS server's certificate is made for
# the test, so Windows doesn't trust it. Everything is made in %TEMP%\tn-ftp and deleted afterwards.
#
#   python tests\ftp_client_test.py
import datetime
import os
import shutil
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'out', 'pydeps'))
EXE = os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release', 'ftp_client_test.exe')
OUT = os.path.join(os.environ['TEMP'], 'tn-ftp')


def make_certificate(path):
    """A self-signed certificate and its key, for 127.0.0.1, in one PEM file."""
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import NameOID
    import ipaddress
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, 'Termi-nous test')])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(days=1))
            .not_valid_after(now + datetime.timedelta(days=2))
            .add_extension(x509.SubjectAlternativeName([x509.IPAddress(ipaddress.ip_address('127.0.0.1'))]), False)
            .sign(key, hashes.SHA256()))
    with open(path, 'wb') as f:
        f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.TraditionalOpenSSL,
                                  serialization.NoEncryption()))
        f.write(cert.public_bytes(serialization.Encoding.PEM))


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
    s.close()
    return port


def start_server(root, mode, cert=None):
    port = free_port()
    args = [sys.executable, os.path.join(HERE, 'ftp_test_server.py'), root, str(port), mode] + ([cert] if cert else [])
    server = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(50):
        try:
            socket.create_connection(('127.0.0.1', port), 0.2).close()
            return server, port
        except OSError:
            time.sleep(0.1)
    server.kill()
    raise SystemExit('The test server did not start.')


def main():
    if not os.path.exists(EXE):
        raise SystemExit('Build first: %s is missing.' % EXE)
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    cert = os.path.join(OUT, 'server.pem')
    make_certificate(cert)
    failures = 0
    for mode in ('tls', 'plain'):
        root, work = os.path.join(OUT, mode, 'server'), os.path.join(OUT, mode, 'work')
        os.makedirs(root)
        os.makedirs(work)
        server, port = start_server(root, mode, cert if mode == 'tls' else None)
        try:
            failures += subprocess.call([EXE, str(port), mode, root, work], timeout=300) != 0
        finally:
            server.kill()
            server.wait()
    shutil.rmtree(OUT, ignore_errors=True)
    raise SystemExit(1 if failures else 0)


if __name__ == '__main__':
    main()
