#pragma once
#include <string>

// A P-256 key and a certificate signed with it, as PEM, and the SHA-256 of the certificate.
bool CreateCertificate( std::string& CertPem, std::string& KeyPem, unsigned char Sha256[32] );
