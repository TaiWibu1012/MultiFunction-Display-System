#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${REPO_ROOT}/keys}"

TMP_DIR="$(mktemp -d)"
cleanup() {
    rm -rf "${TMP_DIR}"
}
trap cleanup EXIT

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

cat > "${TMP_DIR}/ca.cnf" << 'EOF'
[ req ]
prompt             = no
distinguished_name = dn
x509_extensions    = v3_ca

[ dn ]
O  = MFDS Development
CN = MFDS Development RAUC CA

[ v3_ca ]
subjectKeyIdentifier   = hash
authorityKeyIdentifier = keyid:always,issuer
basicConstraints       = critical,CA:TRUE
keyUsage               = critical,keyCertSign,cRLSign
EOF

cat > "${TMP_DIR}/leaf.ext" << 'EOF'
subjectKeyIdentifier   = hash
authorityKeyIdentifier = keyid,issuer
basicConstraints       = critical,CA:FALSE
keyUsage               = critical,digitalSignature
extendedKeyUsage       = codeSigning
EOF

echo "[gen_rauc_dev_pki] Generating ECDSA P-256 CA in ${OUT_DIR}..."
openssl ecparam -name prime256v1 -genkey -noout -out "${OUT_DIR}/ca.key.pem"
openssl req -new -x509 -sha256 -days 3650 \
    -key "${OUT_DIR}/ca.key.pem" \
    -config "${TMP_DIR}/ca.cnf" \
    -out "${OUT_DIR}/ca.cert.pem"

echo "[gen_rauc_dev_pki] Generating 10-year ECDSA P-256 dev signing keypair..."
openssl ecparam -name prime256v1 -genkey -noout -out "${OUT_DIR}/development-1.key.pem"
openssl req -new -sha256 \
    -key "${OUT_DIR}/development-1.key.pem" \
    -subj "/O=MFDS Development/CN=MFDS Development Signing 1" \
    -out "${TMP_DIR}/development-1.csr.pem"

openssl x509 -req -sha256 -days 3650 \
    -in "${TMP_DIR}/development-1.csr.pem" \
    -CA "${OUT_DIR}/ca.cert.pem" \
    -CAkey "${OUT_DIR}/ca.key.pem" \
    -CAcreateserial \
    -CAserial "${TMP_DIR}/ca.srl" \
    -extfile "${TMP_DIR}/leaf.ext" \
    -out "${OUT_DIR}/development-1.cert.pem"

chmod 0600 "${OUT_DIR}/ca.key.pem" "${OUT_DIR}/development-1.key.pem"
chmod 0644 "${OUT_DIR}/ca.cert.pem" "${OUT_DIR}/development-1.cert.pem"

openssl verify -CAfile "${OUT_DIR}/ca.cert.pem" "${OUT_DIR}/development-1.cert.pem"
echo "[gen_rauc_dev_pki] Generated and verified RAUC dev PKI in ${OUT_DIR}"
