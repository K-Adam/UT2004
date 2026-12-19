#include "WebRtcCert.h"

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/pem.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/x509_crt.h>
#include <cstdio>
#include <cstring>
#include <ctime>

static bool Validity( time_t Time, char (&Out)[16] )
{
	struct tm Tm;
	return gmtime_r( &Time, &Tm ) && strftime( Out, sizeof(Out), "%Y%m%d%H%M%S", &Tm )==14;
}

bool CreateCertificate( std::string& CertPem, std::string& KeyPem, unsigned char Sha256[32] )
{
	mbedtls_entropy_context Entropy;
	mbedtls_ctr_drbg_context Drbg;
	mbedtls_pk_context Key;
	mbedtls_x509write_cert Crt;
	mbedtls_entropy_init( &Entropy );
	mbedtls_ctr_drbg_init( &Drbg );
	mbedtls_pk_init( &Key );
	mbedtls_x509write_crt_init( &Crt );

	time_t Now = time( nullptr );
	char NotBefore[16], NotAfter[16];
	unsigned char Serial[4];
	// The DER is written at the end of the buffer.
	unsigned char Der[1024];
	unsigned char Pem[2048];
	int DerLen = 0;
	size_t PemLen = 0;
	bool Ok = Validity( Now-3600, NotBefore ) && Validity( Now+365L*24*3600, NotAfter )
		&& mbedtls_ctr_drbg_seed( &Drbg, mbedtls_entropy_func, &Entropy, nullptr, 0 )==0
		&& mbedtls_ctr_drbg_random( &Drbg, Serial, sizeof(Serial) )==0
		&& mbedtls_pk_setup( &Key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY) )==0
		&& mbedtls_ecp_gen_key( MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(Key), mbedtls_ctr_drbg_random, &Drbg )==0;
	if( Ok )
	{
		// Positive and without a leading zero byte, which DER parsers reject
		Serial[0] = (Serial[0] & 0x7f) | 0x40;
		mbedtls_x509write_crt_set_subject_key( &Crt, &Key );
		mbedtls_x509write_crt_set_issuer_key( &Crt, &Key );
		mbedtls_x509write_crt_set_md_alg( &Crt, MBEDTLS_MD_SHA256 );
		Ok = mbedtls_x509write_crt_set_serial_raw( &Crt, Serial, sizeof(Serial) )==0
			&& mbedtls_x509write_crt_set_validity( &Crt, NotBefore, NotAfter )==0
			&& mbedtls_x509write_crt_set_subject_name( &Crt, "CN=ut2004" )==0
			&& mbedtls_x509write_crt_set_issuer_name( &Crt, "CN=ut2004" )==0
			&& (DerLen = mbedtls_x509write_crt_der( &Crt, Der, sizeof(Der), mbedtls_ctr_drbg_random, &Drbg ))>0;
	}
	// Each signature differs, so the PEM and the hash both come from this one DER.
	const unsigned char* Cert = Der + sizeof(Der) - DerLen;
	Ok = Ok && mbedtls_sha256( Cert, DerLen, Sha256, 0 )==0
		&& mbedtls_pem_write_buffer( "-----BEGIN CERTIFICATE-----\n", "-----END CERTIFICATE-----\n", Cert, DerLen, Pem, sizeof(Pem), &PemLen )==0;
	if( Ok )
	{
		CertPem.assign( (const char*)Pem );
		Ok = mbedtls_pk_write_key_pem( &Key, Pem, sizeof(Pem) )==0;
		KeyPem.assign( (const char*)Pem );
	}
	mbedtls_x509write_crt_free( &Crt );
	mbedtls_pk_free( &Key );
	mbedtls_ctr_drbg_free( &Drbg );
	mbedtls_entropy_free( &Entropy );
	return Ok;
}

bool CheckCertificate( const std::string& CertPem, const std::string& KeyPem, long MinSeconds, unsigned char Sha256[32] )
{
	mbedtls_entropy_context Entropy;
	mbedtls_ctr_drbg_context Drbg;
	mbedtls_x509_crt Crt;
	mbedtls_pk_context Key;
	mbedtls_entropy_init( &Entropy );
	mbedtls_ctr_drbg_init( &Drbg );
	mbedtls_x509_crt_init( &Crt );
	mbedtls_pk_init( &Key );

	// The parsers take PEM with its terminating zero counted
	char Need[16], Have[16];
	bool Ok = Validity( time( nullptr ) + MinSeconds, Need )
		&& mbedtls_ctr_drbg_seed( &Drbg, mbedtls_entropy_func, &Entropy, nullptr, 0 )==0
		&& mbedtls_x509_crt_parse( &Crt, (const unsigned char*)CertPem.c_str(), CertPem.size()+1 )==0
		&& mbedtls_pk_parse_key( &Key, (const unsigned char*)KeyPem.c_str(), KeyPem.size()+1, nullptr, 0, mbedtls_ctr_drbg_random, &Drbg )==0
		&& mbedtls_pk_check_pair( &Crt.pk, &Key, mbedtls_ctr_drbg_random, &Drbg )==0;
	if( Ok )
	{
		const mbedtls_x509_time& To = Crt.valid_to;
		Ok = snprintf( Have, sizeof(Have), "%04d%02d%02d%02d%02d%02d", To.year, To.mon, To.day, To.hour, To.min, To.sec )==14
			&& strcmp( Have, Need ) > 0 && mbedtls_sha256( Crt.raw.p, Crt.raw.len, Sha256, 0 )==0;
	}
	mbedtls_pk_free( &Key );
	mbedtls_x509_crt_free( &Crt );
	mbedtls_ctr_drbg_free( &Drbg );
	mbedtls_entropy_free( &Entropy );
	return Ok;
}
