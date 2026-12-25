#pragma once

#include "SimpleJson.h"
#include "../../../POEFixer/imgui/imgui.h"
#include "../../../POEFixer/imgui/stb_image.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <vector>
#include <unordered_map>

// POEFixer owns the art and rune index. Decode the local resources off the UI
// thread, then create at most one new device texture per frame, on demand.
class RuneIcons {
    struct Image {
        int w = 0, h = 0;
        std::vector<unsigned char> rgba;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        bool tried = false;
    };
    using Images = std::unordered_map<int, Image>;
    std::future<Images> pending;
    Images images;
    ID3D11Device* device = nullptr;
    bool uploaded = false;

    static std::string Read(const std::filesystem::path& file) {
        std::ifstream input(file, std::ios::binary | std::ios::ate);
        const std::streamoff n = input.tellg();
        if (n <= 0 || n > 2*1024*1024) return {};
        std::string result(static_cast<size_t>(n), '\0');
        input.seekg(0);
        if (!input.read(result.data(), n)) return {};
        return result;
    }

    static Images Decode() {
        wchar_t path[MAX_PATH]{};
        const auto n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (!n || n >= MAX_PATH) return {};
        const auto folder = std::filesystem::path(path).parent_path() / L"Resources" / L"runeshape";
        ExpJson::Value root;
        if (!ExpJson::Parse(Read(folder / L"expedition2_recipes.json"), root)) return {};
        const auto* names = root.Get("runes");
        if (!names) return {};
        Images result;
        for (const auto& [key, value] : names->AsObject()) {
            const auto& name = value.AsString();
            if (key.empty() || key.size() > 4 || key.find_first_not_of("0123456789") != std::string::npos ||
                name.empty() || name.size() > 64 || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-") != std::string::npos)
                continue;
            const auto bytes = Read(folder / L"runes" / (name + ".png"));
            if (bytes.empty()) continue;
            const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
            const int len = static_cast<int>(bytes.size());
            int w, h, channels;
            if (!stbi_info_from_memory(data, len, &w, &h, &channels) || w < 1 || h < 1 || w > 512 || h > 512) continue;
            std::unique_ptr<unsigned char, decltype(&stbi_image_free)> pixels(
                stbi_load_from_memory(data, len, &w, &h, &channels, 4), stbi_image_free);
            if (!pixels) continue;
            auto& image = result[std::stoi(key)];
            image.w = w;
            image.h = h;
            image.rgba.assign(pixels.get(), pixels.get()+w*h*4);
            if (result.size() >= 128) break;
        }
        return result;
    }

public:
    void Start() {
        try { pending = std::async(std::launch::async, &Decode); }
        catch (const std::system_error&) {} // Icons are optional.
    }

    void Clear() {
        pending = {};
        images.clear();
        device = nullptr;
    }

    void BeginFrame(void* d3d) {
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try { images = pending.get(); }
            catch (const std::exception&) { images.clear(); }
        }
        if (device != d3d) {
            device = static_cast<ID3D11Device*>(d3d);
            for (auto& [id, image] : images) {
                image.view.Reset();
                image.tried = false;
            }
        }
        uploaded = false;
    }

    ImTextureID Get(int id) {
        auto it = images.find(id);
        if (!device || it == images.end()) return 0;
        auto& image = it->second;
        if (!image.tried && !uploaded) {
            image.tried = uploaded = true;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = image.w;
            desc.Height = image.h;
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{image.rgba.data(), static_cast<UINT>(image.w*4), 0};
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            if (SUCCEEDED(device->CreateTexture2D(&desc, &init, &texture)))
                device->CreateShaderResourceView(texture.Get(), nullptr, &image.view);
        }
        return reinterpret_cast<ImTextureID>(image.view.Get());
    }
};
