#include "WebRtcCert.h"

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <ctime>
#include <random>

bool CreateCertificate( std::string& CertPem, std::string& KeyPem, unsigned char Sha256[32] )
{
	EVP_PKEY* PKey = EVP_EC_gen("P-256");
	X509* X = X509_new();
	bool Ok = PKey && X;
	if( Ok )
	{
		std::random_device Random;
		ASN1_INTEGER_set( X509_get_serialNumber(X), Random() & 0x7fffffff );
		X509_gmtime_adj( X509_getm_notBefore(X), -3600 );
		X509_gmtime_adj( X509_getm_notAfter(X), 365L*24*3600 );
		X509_set_pubkey( X, PKey );
		X509_NAME* Name = X509_get_subject_name( X );
		X509_NAME_add_entry_by_txt( Name, "CN", MBSTRING_ASC, (const unsigned char*)"ut2004", -1, -1, 0 );
		X509_set_issuer_name( X, Name );
		Ok = X509_sign( X, PKey, EVP_sha256() ) > 0;
	}
	BIO* CertBio = BIO_new( BIO_s_mem() );
	BIO* KeyBio = BIO_new( BIO_s_mem() );
	unsigned int MdLen = 0;
	Ok = Ok && PEM_write_bio_X509( CertBio, X ) && PEM_write_bio_PrivateKey( KeyBio, PKey, NULL, NULL, 0, NULL, NULL )
		&& X509_digest( X, EVP_sha256(), Sha256, &MdLen );
	if( Ok )
	{
		char* P;
		long Len = BIO_get_mem_data( CertBio, &P );
		CertPem.assign( P, Len );
		Len = BIO_get_mem_data( KeyBio, &P );
		KeyPem.assign( P, Len );
	}
	BIO_free( CertBio );
	BIO_free( KeyBio );
	X509_free( X );
	EVP_PKEY_free( PKey );
	return Ok;
}

bool CheckCertificate( const std::string& CertPem, const std::string& KeyPem, long MinSeconds, unsigned char Sha256[32] )
{
	BIO* CertBio = BIO_new_mem_buf( CertPem.data(), (int)CertPem.size() );
	BIO* KeyBio = BIO_new_mem_buf( KeyPem.data(), (int)KeyPem.size() );
	X509* X = CertBio ? PEM_read_bio_X509( CertBio, NULL, NULL, NULL ) : NULL;
	// No passphrase, the default would ask for one on the terminal
	pem_password_cb* NoPassword = []( char*, int, int, void* ) { return 0; };
	EVP_PKEY* PKey = KeyBio ? PEM_read_bio_PrivateKey( KeyBio, NULL, NoPassword, NULL ) : NULL;
	time_t Until = time( NULL ) + MinSeconds;
	unsigned int MdLen = 0;
	bool Ok = X && PKey && X509_check_private_key( X, PKey )==1
		&& X509_cmp_time( X509_get0_notAfter(X), &Until ) > 0
		&& X509_digest( X, EVP_sha256(), Sha256, &MdLen ) && MdLen==32;
	EVP_PKEY_free( PKey );
	X509_free( X );
	BIO_free( KeyBio );
	BIO_free( CertBio );
	return Ok;
}
