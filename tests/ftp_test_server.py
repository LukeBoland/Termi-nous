# An FTP server for the FTP plugin's tests: pyftpdlib (an independent implementation), installed for the tests only
# into out\pydeps with
#
#   python -m pip install --target out\pydeps pyftpdlib pyopenssl
#
# Serves ROOT on 127.0.0.1:PORT to the user "tester" (password "tn-ftp-pass") and to anonymous, read and write. MODE
# "tls" requires TLS on both connections (explicit, AUTH TLS) with the certificate and key in CERT; "plain" has none.
#
#   python tests\ftp_test_server.py ROOT PORT tls|plain [CERT]
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'out', 'pydeps'))

from pyftpdlib.authorizers import DummyAuthorizer  # noqa: E402
from pyftpdlib.handlers import FTPHandler, TLS_FTPHandler  # noqa: E402
from pyftpdlib.servers import FTPServer  # noqa: E402

USER, PASSWORD = 'tester', 'tn-ftp-pass'


def main():
    root, port, mode = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    authorizer = DummyAuthorizer()
    authorizer.add_user(USER, PASSWORD, root, perm='elradfmwMT')
    authorizer.add_anonymous(root, perm='elradfmwMT')
    if mode == 'tls':
        handler = TLS_FTPHandler
        handler.certfile = sys.argv[4]
        handler.tls_control_required = True
        handler.tls_data_required = True
    else:
        handler = FTPHandler
    handler.authorizer = authorizer
    handler.banner = 'Termi-nous test server'
    server = FTPServer(('127.0.0.1', port), handler)
    print('serving %s on %d (%s)' % (root, port, mode), flush=True)
    server.serve_forever()


if __name__ == '__main__':
    main()
