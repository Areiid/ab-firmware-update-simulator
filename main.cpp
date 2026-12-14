#include <openssl/evp.h>

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using Bytes = std::vector<unsigned char>;
using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using Context = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Image {
    unsigned version;
    std::string payload;
    Bytes signature;

    std::string signedBytes() const {
        return "firmware-demo/v1\n" + std::to_string(version) + "\n" + payload;
    }
};

Image sign(EVP_PKEY* privateKey, unsigned version, std::string payload) {
    Image image{version, payload, Bytes(64)};
    const auto message = image.signedBytes();
    Context context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    require(context && EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr,
                                          privateKey) == 1,
            "Could not initialize signing");
    auto size = image.signature.size();
    require(EVP_DigestSign(context.get(), image.signature.data(), &size,
                           reinterpret_cast<const unsigned char*>(message.data()),
                           message.size()) == 1,
            "Could not sign image");
    image.signature.resize(size);
    return image;
}

// These fields model flash contents and survive destruction of a Bootloader.
struct Flash {
    std::array<Image, 2> slots;
    unsigned confirmed = 0;
    enum class Trial { none, pending, attempted };
    Trial trial = Trial::none;
};

enum class PowerCut { none, duringWrite, beforeActivation };

class Bootloader {
public:
    Bootloader(Flash& flash, EVP_PKEY* publicKey)
        : flash_(flash), publicKey_(publicKey) {}

    bool install(const Image& image, PowerCut cut = PowerCut::none) {
        if (flash_.trial != Flash::Trial::none ||
            image.version <= flash_.slots[flash_.confirmed].version ||
            !valid(image)) {
            return false;
        }

        auto& inactive = flash_.slots[1 - flash_.confirmed];
        inactive = image;
        if (cut == PowerCut::duringWrite) {
            // Model a torn write by preserving only part of the payload.
            inactive.payload.resize(inactive.payload.size() / 2);
            return false;
        }

        if (!valid(inactive) || cut == PowerCut::beforeActivation) {
            return false;
        }
        flash_.trial = Flash::Trial::pending;
        return true;
    }

    unsigned boot() {
        runningTrial_ = false;
        if (flash_.trial == Flash::Trial::pending) {
            const auto& candidate = flash_.slots[1 - flash_.confirmed];
            if (valid(candidate)) {
                // Persist the attempt before handing control to the firmware.
                flash_.trial = Flash::Trial::attempted;
                runningTrial_ = true;
                return candidate.version;
            }
        }

        flash_.trial = Flash::Trial::none;
        const auto& confirmed = flash_.slots[flash_.confirmed];
        require(valid(confirmed), "Confirmed firmware failed signature verification");
        return confirmed.version;
    }

    void confirmHealthy() {
        require(runningTrial_ && flash_.trial == Flash::Trial::attempted,
                "No running trial to confirm");
        // This simulator treats committing this metadata as one atomic operation.
        flash_.confirmed = 1 - flash_.confirmed;
        flash_.trial = Flash::Trial::none;
        runningTrial_ = false;
    }

private:
    bool valid(const Image& image) const {
        const auto message = image.signedBytes();
        Context context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        require(context && EVP_DigestVerifyInit(context.get(), nullptr, nullptr,
                                                nullptr, publicKey_) == 1,
                "Could not initialize signature verification");
        return EVP_DigestVerify(context.get(), image.signature.data(),
                                image.signature.size(),
                                reinterpret_cast<const unsigned char*>(message.data()),
                                message.size()) == 1;
    }

    Flash& flash_;
    EVP_PKEY* publicKey_;
    bool runningTrial_ = false;
};

int main() {
    try {
        Key privateKey(EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), EVP_PKEY_free);
        require(privateKey != nullptr, "Could not generate signing key");
        std::array<unsigned char, 32> publicBytes{};
        auto size = publicBytes.size();
        require(EVP_PKEY_get_raw_public_key(privateKey.get(), publicBytes.data(), &size) == 1,
                "Could not export public key");
        Key publicKey(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
                                                 publicBytes.data(), size), EVP_PKEY_free);
        require(publicKey != nullptr, "Could not load public key");

        const auto factory = sign(privateKey.get(), 1, "factory firmware");
        const auto update = sign(privateKey.get(), 2, "updated firmware");
        Flash flash{{factory, {}}};
        auto restart = [&] { return Bootloader(flash, publicKey.get()); };
        require(restart().boot() == 1, "Factory boot failed");

        auto tampered = update;
        tampered.payload += "modified";
        require(!restart().install(tampered), "Tampered update was accepted");
        std::cout << "PASS: Tampered update rejected\n";

        require(!restart().install(update, PowerCut::duringWrite),
                "Interrupted write activated firmware");
        require(restart().boot() == 1, "Could not boot after interrupted write");
        std::cout << "PASS: Power loss during write -> booted v1\n";

        require(!restart().install(update, PowerCut::beforeActivation),
                "Interrupted update activated firmware");
        require(restart().boot() == 1, "Could not boot after interrupted activation");
        std::cout << "PASS: Power loss before activation -> booted v1\n";

        require(restart().install(update), "Could not stage update");
        require(restart().boot() == 2, "Trial boot failed");
        require(restart().boot() == 1, "Unconfirmed trial did not roll back");
        std::cout << "PASS: Reboot during unconfirmed trial -> rolled back to v1\n";

        require(restart().install(update), "Could not stage update again");
        auto trial = restart();
        require(trial.boot() == 2, "Retried trial boot failed");
        trial.confirmHealthy();
        require(restart().boot() == 2, "Confirmed boot failed");
        require(!restart().install(factory), "Older firmware was accepted");
        std::cout << "PASS: Healthy v2 confirmed, rebooted and rejected v1 downgrade\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
