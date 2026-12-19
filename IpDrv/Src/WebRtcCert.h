#pragma once
#include <string>

// A P-256 key and a certificate signed with it, as PEM, and the SHA-256 of the certificate.
bool CreateCertificate( std::string& CertPem, std::string& KeyPem, unsigned char Sha256[32] );

// A stored pair passes when both parse, the key is the certificate's, and the certificate is valid for MinSeconds more.
bool CheckCertificate( const std::string& CertPem, const std::string& KeyPem, long MinSeconds, unsigned char Sha256[32] );
