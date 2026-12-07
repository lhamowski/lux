#include <lux/io/net/ssl_utils.hpp>

#ifdef _WIN32
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <wincrypt.h>
#endif

namespace lux::net {

void set_default_ssl_verify_paths(lux::net::base::ssl_context& ssl_context)
{
#ifdef _WIN32
    const HCERTSTORE system_store{CertOpenSystemStoreA(0, "ROOT")};
    if (system_store != nullptr)
    {
        // Adds to the context's own store, so certificate authorities and settings loaded into it earlier are kept
        X509_STORE* const store{SSL_CTX_get_cert_store(ssl_context.native_handle())};

        PCCERT_CONTEXT cert_context{nullptr};
        while ((cert_context = CertEnumCertificatesInStore(system_store, cert_context)) != nullptr)
        {
            const auto* encoded{reinterpret_cast<const unsigned char*>(cert_context->pbCertEncoded)};
            X509* const x509{d2i_X509(nullptr, &encoded, cert_context->cbCertEncoded)};
            if (x509 != nullptr)
            {
                X509_STORE_add_cert(store, x509); // A certificate already in the store is ignored
                X509_free(x509);
            }
        }

        CertCloseStore(system_store, 0);
    }
#endif

    ssl_context.set_default_verify_paths();
}

} // namespace lux::net
