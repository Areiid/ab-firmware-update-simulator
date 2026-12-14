#include <openssl/evp.h>

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using Context = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Image {
    unsigned version = 0;
    std::string payload;
    std::array<unsigned char, 64> signature{};

    std::string signedBytes() const {
        return "firmware-practice\n" + std::to_string(version) + "\n" + payload;
    }
};

Image signImage(EVP_PKEY* privateKey, unsigned version, const std::string& payload) {
    Image image{version, payload};
    const auto bytes = image.signedBytes();

    Context context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    require(context && EVP_DigestSignInit(context.get(), nullptr, nullptr,
                                         nullptr, privateKey) == 1,
            "Could not initialize signing");

    auto signatureSize = image.signature.size();
    require(EVP_DigestSign(context.get(), image.signature.data(), &signatureSize,
                           reinterpret_cast<const unsigned char*>(bytes.data()),
                           bytes.size()) == 1 &&
                signatureSize == image.signature.size(),
            "Could not sign firmware");

    return image;
}

enum class Trial { none, pending, attempted };
enum class PowerCut { none, duringWrite, beforeActivation };

struct Flash {
    std::array<Image, 2> slots{};
    unsigned confirmedSlot = 0;
    Trial trial = Trial::none;
};

class Bootloader {
public:
    Bootloader(Flash& flash, EVP_PKEY* publicKey)
        : flash_(flash), publicKey_(publicKey) {}

    bool install(const Image& update, PowerCut cut = PowerCut::none) {
        if (flash_.trial != Trial::none ||
            update.version <= flash_.slots[flash_.confirmedSlot].version ||
            !verify(update)) {
            return false;
        }

        auto& target = flash_.slots[1 - flash_.confirmedSlot];
        target = update;

        if (cut == PowerCut::duringWrite) {
            target.payload.resize(target.payload.size() / 2);
            return false;
        }

        if (!verify(target) || cut == PowerCut::beforeActivation) {
            return false;
        }

        flash_.trial = Trial::pending;
        return true;
    }

    unsigned boot() {
        runningTrial_ = false;

        if (flash_.trial == Trial::pending) {
            const unsigned candidate = 1 - flash_.confirmedSlot;

            if (verify(flash_.slots[candidate])) {
                flash_.trial = Trial::attempted;
                runningTrial_ = true;
                return candidate;
            }
        }

        flash_.trial = Trial::none;
        require(verify(flash_.slots[flash_.confirmedSlot]),
                "Confirmed firmware failed signature verification");
        return flash_.confirmedSlot;
    }

    void confirmHealthy() {
        require(runningTrial_ && flash_.trial == Trial::attempted,
                "No running trial to confirm");

        flash_.confirmedSlot = 1 - flash_.confirmedSlot;
        flash_.trial = Trial::none;
        runningTrial_ = false;
    }

private:
    bool verify(const Image& image) const {
        const auto bytes = image.signedBytes();

        Context context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        require(context && EVP_DigestVerifyInit(context.get(), nullptr, nullptr,
                                               nullptr, publicKey_) == 1,
                "Could not initialize verification");

        return EVP_DigestVerify(
                   context.get(), image.signature.data(), image.signature.size(),
                   reinterpret_cast<const unsigned char*>(bytes.data()),
                   bytes.size()) == 1;
    }

    Flash& flash_;
    EVP_PKEY* publicKey_;
    bool runningTrial_ = false;
};

int main() {
    try {
        Key privateKey(EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), EVP_PKEY_free);
        require(privateKey != nullptr, "Could not generate a signing key");

        std::array<unsigned char, 32> publicBytes{};
        auto publicSize = publicBytes.size();
        require(EVP_PKEY_get_raw_public_key(privateKey.get(), publicBytes.data(),
                                            &publicSize) == 1,
                "Could not export the public key");

        Key publicKey(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
                                                 publicBytes.data(), publicSize),
                      EVP_PKEY_free);
        require(publicKey != nullptr, "Could not load the public key");

        constexpr unsigned slotA = 0;
        constexpr unsigned slotB = 1;
        Flash flash;
        flash.slots[slotA] = signImage(privateKey.get(), 1, "factory firmware");
        const Image update = signImage(privateKey.get(), 2, "updated firmware");

        // Each simulated reboot creates a new bootloader using the same flash.
        auto restart = [&] { return Bootloader(flash, publicKey.get()); };

        require(restart().boot() == slotA, "Factory boot failed");
        std::cout << "Booting firmware v" << flash.slots[slotA].version
                  << " from Slot A\n";

        require(restart().install(update), "Could not stage v2");
        std::cout << "Staged firmware v" << flash.slots[slotB].version
                  << " in Slot B\n";

        require(restart().boot() == slotB, "Trial boot failed");
        std::cout << "Trial boot: firmware v" << flash.slots[slotB].version
                  << " from Slot B\n";

        require(restart().boot() == slotA, "Unconfirmed trial did not roll back");
        std::cout << "Reboot: rolled back to firmware v" << flash.slots[slotA].version
                  << " from Slot A\n";

        auto tampered = update;
        tampered.version = 3;
        require(!restart().install(tampered), "Tampered firmware was accepted");
        std::cout << "PASS: Tampered firmware rejected\n";

        require(!restart().install(update, PowerCut::duringWrite),
                "Interrupted write staged an update");
        require(restart().boot() == slotA, "Could not boot after interrupted write");
        std::cout << "PASS: Power loss during write booted Slot A\n";

        require(!restart().install(update, PowerCut::beforeActivation),
                "Interrupted activation staged an update");
        require(restart().boot() == slotA, "Could not boot after interrupted activation");
        std::cout << "PASS: Power loss before activation booted Slot A\n";

        require(restart().install(update), "Could not stage v2 again");
        auto trial = restart();
        require(trial.boot() == slotB, "Second trial boot failed");
        trial.confirmHealthy();
        require(restart().boot() == slotB, "Confirmed v2 did not stay active");
        std::cout << "PASS: Confirmed firmware v2 stayed active in Slot B\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }

    return 0;
}