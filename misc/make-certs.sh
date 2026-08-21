#!/bin/sh
#
# Generate TLS certificates for Open5GS network elements
#
# Usage: ./make-certs.sh <output_dir>
# Example: ./make-certs.sh /usr/local/src/open5gs/install/etc/open5gs/tls
#
# Domains:
#   4G (EPC): epc.mnc001.mcc001.3gppnetwork.org
#   5G (5GC): 5gc.mnc001.mcc001.3gppnetwork.org
#   IMS:      ims.mnc001.mcc001.3gppnetwork.org

if [ 1 -ne $# ]; then
    echo "Usage: $0 <output_dir>"
    echo "Example: $0 /usr/local/src/open5gs/install/etc/open5gs/tls"
    exit 1
fi

OUTPUT_DIR="$1"
DAYS=3650
MCC_MNC="mnc001.mcc001"

# Domains
EPC_DOMAIN="epc.${MCC_MNC}.3gppnetwork.org"
FIVEGC_DOMAIN="5gc.${MCC_MNC}.3gppnetwork.org"
IMS_DOMAIN="ims.${MCC_MNC}.3gppnetwork.org"

mkdir -p "$OUTPUT_DIR"

# Clean old CA state
rm -rf demoCA
mkdir demoCA
echo 01 > demoCA/serial
touch demoCA/index.txt

echo "=========================================="
echo " Generating CA certificate"
echo "=========================================="

openssl req -new -x509 -days $DAYS -newkey rsa:2048 -nodes \
    -keyout "$OUTPUT_DIR/ca.key" -out "$OUTPUT_DIR/ca.crt" \
    -subj "/CN=open5gs-ca/C=SY/ST=Damascus/O=Open5GS"

echo ""
echo "=========================================="
echo " 4G EPC elements (${EPC_DOMAIN})"
echo "=========================================="

EPC_ELEMENTS="hss mme pcrf smf ocs"
for elem in $EPC_ELEMENTS; do
    FQDN="${elem}.${EPC_DOMAIN}"
    echo "  Generating cert for ${FQDN} ..."

    openssl genpkey -algorithm rsa -pkeyopt rsa_keygen_bits:2048 \
        -out "$OUTPUT_DIR/${elem}.key" 2>/dev/null
    openssl req -new -key "$OUTPUT_DIR/${elem}.key" \
        -out "$OUTPUT_DIR/${elem}.csr" \
        -subj "/CN=${FQDN}/C=SY/ST=Damascus/O=Open5GS" 2>/dev/null
    openssl ca -batch -notext -days $DAYS \
        -keyfile "$OUTPUT_DIR/ca.key" -cert "$OUTPUT_DIR/ca.crt" \
        -in "$OUTPUT_DIR/${elem}.csr" -out "$OUTPUT_DIR/${elem}.crt" \
        -outdir . 2>/dev/null
    rm -f "$OUTPUT_DIR/${elem}.csr"
done

echo ""
echo "=========================================="
echo " 5GC elements (${FIVEGC_DOMAIN})"
echo "=========================================="

FIVEGC_ELEMENTS="amf ausf bsf nrf nssf pcf scp smf udm udr"
for elem in $FIVEGC_ELEMENTS; do
    FQDN="${elem}.${FIVEGC_DOMAIN}"
    echo "  Generating cert for ${FQDN} ..."

    # 5G elements use "5g_<elem>" filename to avoid conflict with 4G smf
    if [ "$elem" = "smf" ]; then
        CERT_NAME="smf_5g"
    else
        CERT_NAME="$elem"
    fi

    openssl genpkey -algorithm rsa -pkeyopt rsa_keygen_bits:2048 \
        -out "$OUTPUT_DIR/${CERT_NAME}.key" 2>/dev/null
    openssl req -new -key "$OUTPUT_DIR/${CERT_NAME}.key" \
        -out "$OUTPUT_DIR/${CERT_NAME}.csr" \
        -subj "/CN=${FQDN}/C=SY/ST=Damascus/O=Open5GS" 2>/dev/null
    openssl ca -batch -notext -days $DAYS \
        -keyfile "$OUTPUT_DIR/ca.key" -cert "$OUTPUT_DIR/ca.crt" \
        -in "$OUTPUT_DIR/${CERT_NAME}.csr" -out "$OUTPUT_DIR/${CERT_NAME}.crt" \
        -outdir . 2>/dev/null
    rm -f "$OUTPUT_DIR/${CERT_NAME}.csr"
done

echo ""
echo "=========================================="
echo " IMS elements (${IMS_DOMAIN})"
echo "=========================================="

IMS_ELEMENTS="pcscf scscf icscf"
for elem in $IMS_ELEMENTS; do
    FQDN="${elem}.${IMS_DOMAIN}"
    echo "  Generating cert for ${FQDN} ..."

    openssl genpkey -algorithm rsa -pkeyopt rsa_keygen_bits:2048 \
        -out "$OUTPUT_DIR/${elem}.key" 2>/dev/null
    openssl req -new -key "$OUTPUT_DIR/${elem}.key" \
        -out "$OUTPUT_DIR/${elem}.csr" \
        -subj "/CN=${FQDN}/C=SY/ST=Damascus/O=Open5GS" 2>/dev/null
    openssl ca -batch -notext -days $DAYS \
        -keyfile "$OUTPUT_DIR/ca.key" -cert "$OUTPUT_DIR/ca.crt" \
        -in "$OUTPUT_DIR/${elem}.csr" -out "$OUTPUT_DIR/${elem}.crt" \
        -outdir . 2>/dev/null
    rm -f "$OUTPUT_DIR/${elem}.csr"
done

# Cleanup
rm -rf demoCA
rm -f *.pem

echo ""
echo "=========================================="
echo " Certificates generated in: ${OUTPUT_DIR}"
echo "=========================================="
echo ""
echo " Files:"
ls -la "$OUTPUT_DIR"/*.crt "$OUTPUT_DIR"/*.key 2>/dev/null | \
    awk '{print "  " $NF}'
