#include <cstdio>
#include <cmath>
#include <cassert>
#include <cstring>
#include "earth_math.h"
#include "voice.h"
#include "network.h"
#include "crypto_safety.h"

int main() {
    std::printf("=== Google Earth VR Multiplayer & Security Verification Suite ===\n");

    // 1. Test Keyhole <-> LatLonAlt conversion (matching Earth.exe 0x2ad5d0)
    {
        double lat_in = 48.8584, lon_in = 2.2945, alt_in = 320.0; // Eiffel Tower, Paris
        EarthMath::Vec3d kh = EarthMath::LatLonAltToKeyhole(lat_in, lon_in, alt_in);
        double lat_out = 0, lon_out = 0, alt_out = 0;
        EarthMath::KeyholeToLatLonAlt(kh, lat_out, lon_out, alt_out);

        double err_lat = std::fabs(lat_in - lat_out);
        double err_lon = std::fabs(lon_in - lon_out);
        double err_alt = std::fabs(alt_in - alt_out);
        std::printf("[Test 1] Paris Lat/Lon/Alt -> Keyhole -> Lat/Lon/Alt: err=(%.2e deg, %.2e deg, %.2e m)\n",
                    err_lat, err_lon, err_alt);
        assert(err_lat < 1e-7 && err_lon < 1e-7 && err_alt < 1e-3);
    }

    // 2. Test Cross-Player Scale & Antipodal Transformation (Human in New York vs Giant in Australia)
    {
        EarthMath::Vec3d ny_kh = EarthMath::LatLonAltToKeyhole(40.7128, -74.0060, 2.0);
        EarthMath::Sim3d sim_a;
        sim_a.scale = 1.0;
        sim_a.rotation = EarthMath::Quatd(0.1, 0.2, 0.3, 0.9).Normalized();
        EarthMath::Vec3d local_hmd_start_a{0.0, 1.7, 0.0};
        sim_a.translation = local_hmd_start_a - sim_a.rotation.Rotate(ny_kh) * sim_a.scale;

        EarthMath::Vec3d ny_kh_recovered = sim_a.TransformPointFromStartToKeyhole(local_hmd_start_a);
        double rt_err = (ny_kh_recovered - ny_kh).Length();
        std::printf("[Test 2a] Player A Start->Keyhole roundtrip error at 6,371 km radius: %.6e meters\n", rt_err);
        assert(rt_err < 1e-6);

        EarthMath::Vec3d antipode_kh = ny_kh * -1.0;
        double viewer_scale_b = 1000000.0;

        EarthMath::Vec3d b_in_a_start = sim_a.TransformPointFromKeyholeToStart(antipode_kh);
        double dist_in_a_start = (b_in_a_start - local_hmd_start_a).Length();
        double rel_scale_b_in_a = sim_a.scale * viewer_scale_b;
        bool occluded = EarthMath::IsOccludedByEarthSphere(ny_kh, antipode_kh);

        std::printf("[Test 2b] Antipodal Giant in Player A Start Space: dist=%.1f km, relative_scale=%.1fx, occluded_by_earth=%s\n",
                    dist_in_a_start * 0.001, rel_scale_b_in_a, occluded ? "true" : "false");
        assert(std::fabs(dist_in_a_start - 2.0 * (EarthMath::kEarthRadiusMeters + 2.0)) < 1.0);
        assert(std::fabs(rel_scale_b_in_a - 1000000.0) < 1e-3);
        assert(occluded == true);
    }

    // 3. Test IMA-ADPCM 16kHz Global Voice Codec roundtrip
    {
        int16_t pcm_in[EarthVoice::kFrameSamples];
        for (size_t i = 0; i < EarthVoice::kFrameSamples; ++i) {
            double t = static_cast<double>(i) / EarthVoice::kSampleRate;
            pcm_in[i] = static_cast<int16_t>(std::sin(2.0 * 3.14159265 * 440.0 * t) * 12000.0);
        }
        uint8_t encoded[EarthVoice::kAdpcmPayloadBytes] = {};
        int16_t pcm_out[EarthVoice::kFrameSamples] = {};

        EarthVoice::GlobalVoiceManager::EncodeAdpcm(pcm_in, EarthVoice::kFrameSamples, encoded);
        EarthVoice::GlobalVoiceManager::DecodeAdpcm(encoded, EarthVoice::kAdpcmPayloadBytes, pcm_out, EarthVoice::kFrameSamples);

        double signal_power = 0.0, noise_power = 0.0;
        for (size_t i = 16; i < EarthVoice::kFrameSamples; ++i) {
            double s = pcm_in[i];
            double n = pcm_in[i] - pcm_out[i];
            signal_power += s * s;
            noise_power += n * n;
        }
        double snr_db = 10.0 * std::log10(signal_power / (noise_power + 1.0));
        std::printf("[Test 3a] IMA-ADPCM 16kHz Voice Codec (320 samples -> %u bytes): SNR = %.2f dB\n",
                    EarthVoice::kAdpcmPayloadBytes, snr_db);
        assert(snr_db > 18.0);

        // 3a'. Streaming codec: state carried across frames, so the second frame is clean from its
        // very first sample (a per-frame reset smears the start of every 20 ms frame).
        {
            const size_t kTwo = EarthVoice::kFrameSamples * 2;
            int16_t stream_in[EarthVoice::kFrameSamples * 2];
            for (size_t i = 0; i < kTwo; ++i) {
                double t = static_cast<double>(i) / EarthVoice::kSampleRate;
                stream_in[i] = static_cast<int16_t>((std::sin(2.0 * 3.14159265 * 220.0 * t) * 0.6 +
                                                     std::sin(2.0 * 3.14159265 * 1250.0 * t) * 0.4) * 14000.0);
            }
            EarthVoice::AdpcmState enc;
            uint8_t f0[EarthVoice::kAdpcmPayloadBytes] = {}, f1[EarthVoice::kAdpcmPayloadBytes] = {};
            EarthVoice::GlobalVoiceManager::EncodeAdpcm(stream_in, EarthVoice::kFrameSamples, f0, &enc);
            EarthVoice::GlobalVoiceManager::EncodeAdpcm(stream_in + EarthVoice::kFrameSamples, EarthVoice::kFrameSamples, f1, &enc);

            // Decode only the second packet, as a receiver that lost the first one would.
            int16_t out1[EarthVoice::kFrameSamples] = {};
            EarthVoice::GlobalVoiceManager::DecodeAdpcm(f1, EarthVoice::kAdpcmPayloadBytes, out1, EarthVoice::kFrameSamples);
            double sp = 0.0, np = 0.0;
            for (size_t i = 0; i < EarthVoice::kFrameSamples; ++i) {
                double s = stream_in[EarthVoice::kFrameSamples + i];
                double n = s - out1[i];
                sp += s * s;
                np += n * n;
            }
            double stream_snr = 10.0 * std::log10(sp / (np + 1.0));
            std::printf("[Test 3a'] Streaming IMA-ADPCM (state carried, 2nd frame decoded alone, all samples): SNR = %.2f dB\n",
                        stream_snr);
            assert(stream_snr > 20.0);
        }

        // 3b. Test Hybrid Proximity (Directional Stereo) -> Far-Field (Globally-Audible) Voice Mixing
        EarthMath::Vec3d listener_pos{0.0, 1.7, 0.0};
        EarthMath::Quatd listener_rot{0.0, 0.0, 0.0, 1.0}; // Looking along -Z, Right is +X

        float gl_right = 0.0f, gr_right = 0.0f, blend_right = 1.0f;
        EarthVoice::GlobalVoiceManager::ComputeSpatialVoiceGains(
            listener_pos, listener_rot, {2.0, 1.7, 0.0}, gl_right, gr_right, blend_right);
        assert(blend_right == 0.0f);
        assert(gr_right > gl_right * 4.0f);

        float gl_left = 0.0f, gr_left = 0.0f, blend_left = 1.0f;
        EarthVoice::GlobalVoiceManager::ComputeSpatialVoiceGains(
            listener_pos, listener_rot, {-2.0, 1.7, 0.0}, gl_left, gr_left, blend_left);
        assert(blend_left == 0.0f);
        assert(gl_left > gr_left * 4.0f);

        float gl_mid = 0.0f, gr_mid = 0.0f, blend_mid = 0.0f;
        EarthVoice::GlobalVoiceManager::ComputeSpatialVoiceGains(
            listener_pos, listener_rot, {16.5, 1.7, 0.0}, gl_mid, gr_mid, blend_mid);
        assert(blend_mid > 0.4f && blend_mid < 0.6f);
        assert(gr_mid > gl_mid);

        float gl_far = 0.0f, gr_far = 0.0f, blend_far = 0.0f;
        EarthVoice::GlobalVoiceManager::ComputeSpatialVoiceGains(
            listener_pos, listener_rot, {500.0, 1.7, -200.0}, gl_far, gr_far, blend_far);
        assert(blend_far == 1.0f);
        assert(std::fabs(gl_far - gr_far) < 1e-6f && std::fabs(gl_far - 0.85f) < 1e-4f);

        std::printf("[Test 3b] Hybrid Voice Spatializer: CloseRight=(L:%.2f, R:%.2f, global:%.0f%%), Mid=(L:%.2f, R:%.2f, global:%.0f%%), Far=(L:%.2f, R:%.2f, global:%.0f%%)\n",
                    gl_right, gr_right, blend_right * 100.0f,
                    gl_mid, gr_mid, blend_mid * 100.0f,
                    gl_far, gr_far, blend_far * 100.0f);
    }

    // 4. Test Authenticated Session Management, Salted SHA-256 Password Auth, Lock, Kick/Ban & Anti-Spoofing
    {
        EarthNet::NetworkManager net;
        net.Initialize(nullptr, ".");

        // Verify mod starts Offline (no automatic background lobby join)
        assert(net.GetSessionState() == EarthNet::SessionState::Offline);

        EarthMath::Sim3d dummy_sim;
        dummy_sim.scale = 1.0;
        dummy_sim.rotation = {0, 0, 0, 1};
        dummy_sim.translation = {0, 0, 0};
        EarthMath::Vec3d ctrl_p[2] = {};
        EarthMath::Quatd ctrl_q[2] = {};
        bool ctrl_a[2] = {true, true};

        constexpr uint64_t kPeerFriend   = 0x1111222233334444ULL;
        constexpr uint64_t kPeerAttacker = 0x9999888877776666ULL;
        constexpr uint64_t kPeerLate     = 0x5555666677778888ULL;

        // 4a. Start a password-protected server
        bool started = net.StartServer("GALAXY99");
        assert(started && net.GetSessionState() == EarthNet::SessionState::Hosting);
        assert(net.IsHost() && net.HasServerPassword() && !net.IsSessionLocked());

        // 4b. Verify unauthenticated PosePacket or Wrong-Password JoinRequest is rejected
        EarthNet::JoinRequestPacket bad_req = {};
        bad_req.hdr.type = EarthNet::kPacketJoinRequest;
        bad_req.hdr.sender_id = kPeerAttacker;
        bad_req.lobby_id = net.GetCurrentLobbyId();
        std::snprintf(bad_req.player_name, sizeof(bad_req.player_name), "Attacker");
        EarthSecurity::ComputeJoinAuthHash(net.GetCurrentPasswordSalt(), "WRONG_PASS",
                                           kPeerAttacker, net.GetCurrentLobbyId(), bad_req.auth_hash);
        net.InjectTestPacket(kPeerAttacker, &bad_req, sizeof(bad_req));

        EarthNet::PosePacket atk_pose = {};
        atk_pose.hdr.type = EarthNet::kPacketPose;
        atk_pose.hdr.sender_id = kPeerAttacker;
        atk_pose.hdr.session_token = net.GetCurrentSessionToken();
        atk_pose.hdr.seq = 1;
        std::snprintf(atk_pose.player_name, sizeof(atk_pose.player_name), "Attacker");
        atk_pose.viewer_scale = 1.0;
        atk_pose.hmd_pos_kh = EarthMath::LatLonAltToKeyhole(0.0, 0.0, 10.0);
        atk_pose.hmd_rot_kh = {0, 0, 0, 1};
        net.InjectTestPacket(kPeerAttacker, &atk_pose, sizeof(atk_pose));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().empty());
        std::printf("[Test 4a] Wrong-password & unauthenticated peer packets rejected: OK\n");

        // 4c. Authenticate legitimate friend with salted SHA-256 password hash
        EarthNet::JoinRequestPacket good_req = {};
        good_req.hdr.type = EarthNet::kPacketJoinRequest;
        good_req.hdr.sender_id = kPeerFriend;
        good_req.lobby_id = net.GetCurrentLobbyId();
        std::snprintf(good_req.player_name, sizeof(good_req.player_name), "TestFriendVR");
        EarthSecurity::ComputeJoinAuthHash(net.GetCurrentPasswordSalt(), "GALAXY99",
                                           kPeerFriend, net.GetCurrentLobbyId(), good_req.auth_hash);
        net.InjectTestPacket(kPeerFriend, &good_req, sizeof(good_req));

        // Verify anti-spoofing: attacker pretending to be kPeerFriend is dropped
        EarthNet::PosePacket spoof_pkt = atk_pose;
        spoof_pkt.hdr.sender_id = kPeerFriend; // Claiming to be kPeerFriend
        net.InjectTestPacket(kPeerAttacker, &spoof_pkt, sizeof(spoof_pkt)); // Transport says kPeerAttacker
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().empty());
        std::printf("[Test 4b] Transport sender_id anti-spoofing check verified: OK\n");

        // Send legitimate authenticated PosePacket from kPeerFriend
        EarthNet::PosePacket pkt = {};
        pkt.hdr.type = EarthNet::kPacketPose;
        pkt.hdr.sender_id = kPeerFriend;
        pkt.hdr.session_token = net.GetCurrentSessionToken();
        pkt.hdr.seq = 1;
        std::snprintf(pkt.player_name, sizeof(pkt.player_name), "TestFriendVR");
        pkt.viewer_scale = 50000.0;
        pkt.hmd_pos_kh = EarthMath::LatLonAltToKeyhole(-33.8568, 151.2153, 500.0);
        pkt.hmd_rot_kh = EarthMath::Quatd(0.0, 0.70710678, 0.0, 0.70710678).Normalized();
        pkt.ctrl_active[0] = 1;
        pkt.ctrl_active[1] = 1 | 2; // right controller tracked AND aiming a ping
        pkt.ctrl_pos_kh[0] = pkt.hmd_pos_kh + EarthMath::Vec3d(-15000.0, -10000.0, -20000.0);
        pkt.ctrl_pos_kh[1] = pkt.hmd_pos_kh + EarthMath::Vec3d( 15000.0, -10000.0, -20000.0);
        pkt.ctrl_rot_kh[0] = pkt.hmd_rot_kh;
        pkt.ctrl_rot_kh[1] = pkt.hmd_rot_kh;
        pkt.voice_level = 0.75f;

        net.InjectTestPacket(kPeerFriend, &pkt, sizeof(pkt));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);

        auto remotes = net.GetActiveRemotePlayers();
        assert(remotes.size() == 1);
        const auto& friend_state = remotes[0];
        double pos_err = (friend_state.interp_snap.hmd_pos_kh - pkt.hmd_pos_kh).Length();
        std::printf("[Test 4c] Authenticated Pose Sync: Peer='%s', Scale=%.1fx, PosErr=%.2e m, Voice=%.2f\n",
                    friend_state.name.c_str(), friend_state.interp_snap.viewer_scale, pos_err, friend_state.voice_level);
        assert(friend_state.name == "TestFriendVR");
        assert(std::fabs(friend_state.interp_snap.viewer_scale - 50000.0) < 1.0);
        assert(pos_err < 1e-6);
        assert(friend_state.interp_snap.ctrl_active[0] && friend_state.interp_snap.ctrl_active[1]);
        assert(!friend_state.interp_snap.ctrl_aiming[0] && friend_state.interp_snap.ctrl_aiming[1]);
        std::printf("[Test 4c'] Pointer-line aiming flag carried in pose packet (left idle, right aiming): OK\n");

        // 4d. Test Session Locking (prevents any new player from joining even with correct password)
        net.SetSessionLocked(true);
        assert(net.IsSessionLocked());

        EarthNet::JoinRequestPacket late_req = {};
        late_req.hdr.type = EarthNet::kPacketJoinRequest;
        late_req.hdr.sender_id = kPeerLate;
        late_req.lobby_id = net.GetCurrentLobbyId();
        std::snprintf(late_req.player_name, sizeof(late_req.player_name), "LateJoiner");
        EarthSecurity::ComputeJoinAuthHash(net.GetCurrentPasswordSalt(), "GALAXY99",
                                           kPeerLate, net.GetCurrentLobbyId(), late_req.auth_hash);
        net.InjectTestPacket(kPeerLate, &late_req, sizeof(late_req));

        EarthNet::PosePacket late_pose = pkt;
        late_pose.hdr.sender_id = kPeerLate;
        net.InjectTestPacket(kPeerLate, &late_pose, sizeof(late_pose));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().size() == 1);
        std::printf("[Test 4d] Session Lock enforcement (new joins blocked while locked): OK\n");

        // 4e. Test Kicking a Player (removes from current session, but does NOT ban from rejoining or future sessions)
        net.SetSessionLocked(false);
        net.KickPlayer(kPeerFriend);
        assert(net.GetActiveRemotePlayers().empty());
        assert(!net.IsPlayerBanned(kPeerFriend));

        // Verify kicked player's old in-flight packets are dropped until they re-join
        pkt.hdr.seq = 2;
        net.InjectTestPacket(kPeerFriend, &pkt, sizeof(pkt));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().empty());

        // Verify kicked player CAN rejoin because Kick != Ban
        net.InjectTestPacket(kPeerFriend, &good_req, sizeof(good_req));
        pkt.hdr.seq = 3;
        net.InjectTestPacket(kPeerFriend, &pkt, sizeof(pkt));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().size() == 1);
        std::printf("[Test 4e] Kick enforcement (disconnects immediately, allows rejoining / future sessions): OK\n");

        // 4f. Test Separate Ban & Unban Functions (persists across future sessions until unbanned)
        net.BanPlayer(kPeerFriend, "TestFriendVR");
        assert(net.IsPlayerBanned(kPeerFriend));
        assert(net.GetBannedPlayers().size() == 1);
        assert(net.GetActiveRemotePlayers().empty());

        // Verify banned player cannot rejoin current session
        net.InjectTestPacket(kPeerFriend, &good_req, sizeof(good_req));
        pkt.hdr.seq = 4;
        net.InjectTestPacket(kPeerFriend, &pkt, sizeof(pkt));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().empty());

        // Start a brand-new future session and verify ban still blocks kPeerFriend
        net.StartServer("GALAXY99");
        EarthNet::JoinRequestPacket future_req = {};
        future_req.hdr.type = EarthNet::kPacketJoinRequest;
        future_req.hdr.sender_id = kPeerFriend;
        future_req.lobby_id = net.GetCurrentLobbyId();
        std::snprintf(future_req.player_name, sizeof(future_req.player_name), "TestFriendVR");
        EarthSecurity::ComputeJoinAuthHash(net.GetCurrentPasswordSalt(), "GALAXY99",
                                           kPeerFriend, net.GetCurrentLobbyId(), future_req.auth_hash);
        net.InjectTestPacket(kPeerFriend, &future_req, sizeof(future_req));
        pkt.hdr.session_token = net.GetCurrentSessionToken();
        pkt.hdr.seq = 5;
        net.InjectTestPacket(kPeerFriend, &pkt, sizeof(pkt));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().empty());

        // Now Unban kPeerFriend and verify they can join again
        net.UnbanPlayer(kPeerFriend);
        assert(!net.IsPlayerBanned(kPeerFriend));
        assert(net.GetBannedPlayers().empty());
        net.InjectTestPacket(kPeerFriend, &future_req, sizeof(future_req));
        pkt.hdr.seq = 6;
        net.InjectTestPacket(kPeerFriend, &pkt, sizeof(pkt));
        net.UpdateLocalPoseAndPoll(dummy_sim, {0, 1.7, 0}, {0, 0, 0, 1}, ctrl_p, ctrl_q, ctrl_a);
        assert(net.GetActiveRemotePlayers().size() == 1);
        std::printf("[Test 4f] Separate Ban & Unban functions verified across sessions: OK\n");

        net.CloseServerOrLeave();
        assert(net.GetSessionState() == EarthNet::SessionState::Offline);
        net.Shutdown();
    }

    // 5. Test version.dll proxy forwarding on Earth.exe
    {
        HMODULE hVer = LoadLibraryA("build\\version.dll");
        assert(hVer != nullptr);
        using fn_GetSizeW = DWORD (WINAPI*)(LPCWSTR, LPDWORD);
        using fn_GetInfoW = BOOL (WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
        using fn_VerQueryW = BOOL (WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);

        auto pGetSizeW = reinterpret_cast<fn_GetSizeW>(GetProcAddress(hVer, "GetFileVersionInfoSizeW"));
        auto pGetInfoW = reinterpret_cast<fn_GetInfoW>(GetProcAddress(hVer, "GetFileVersionInfoW"));
        auto pVerQueryW = reinterpret_cast<fn_VerQueryW>(GetProcAddress(hVer, "VerQueryValueW"));
        assert(pGetSizeW && pGetInfoW && pVerQueryW);

        DWORD handle = 0;
        LPCWSTR earth_exe = L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\EarthVR\\Earth.exe";
        if (GetFileAttributesW(earth_exe) == INVALID_FILE_ATTRIBUTES) {
            earth_exe = L"C:\\Windows\\System32\\kernel32.dll";
        }
        DWORD sz = pGetSizeW(earth_exe, &handle);
        assert(sz > 0);
        std::vector<uint8_t> ver_buf(sz);
        BOOL ok = pGetInfoW(earth_exe, 0, sz, ver_buf.data());
        assert(ok == TRUE);
        VS_FIXEDFILEINFO* ffi = nullptr;
        UINT ffi_len = 0;
        ok = pVerQueryW(ver_buf.data(), L"\\", reinterpret_cast<LPVOID*>(&ffi), &ffi_len);
        assert(ok == TRUE && ffi != nullptr && ffi->dwSignature == 0xFEEF04BD);
        std::printf("[Test 5] Proxy version.dll forwarding on Earth.exe: Version=%u.%u.%u.%u (%lu bytes)\n",
                    HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                    HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS), sz);
        FreeLibrary(hVer);
    }

    // 6. Test Location Pinging & Teleportation (to Players and Pinged Locations)
    {
        EarthNet::NetworkManager net;
        net.Initialize(nullptr, ".");
        net.StartServer("");

        constexpr uint64_t kPeerExplorer = 0x2222333344445555ULL;
        EarthNet::JoinRequestPacket join_req = {};
        join_req.hdr.type = EarthNet::kPacketJoinRequest;
        join_req.hdr.sender_id = kPeerExplorer;
        join_req.lobby_id = net.GetCurrentLobbyId();
        std::snprintf(join_req.player_name, sizeof(join_req.player_name), "TokyoGuide");
        net.InjectTestPacket(kPeerExplorer, &join_req, sizeof(join_req));

        // 6a. Verify Raycast Ping onto Earth Sphere (IntersectRayWithEarthSphere)
        EarthMath::Vec3d tokyo_surface_kh = EarthMath::LatLonAltToKeyhole(35.6586, 139.7454, 0.0); // Tokyo Tower
        EarthMath::Vec3d local_hmd_pos{0.0, 1.70, 0.0};
        EarthMath::Quatd local_hmd_rot{0.0, 0.0, 0.0, 1.0};
        EarthMath::Vec3d desired_surface_start{0.0, 1.15, -1.60};
        EarthMath::Sim3d initial_sim = EarthMath::ComputeTeleportSim3d(tokyo_surface_kh, 100.0, desired_surface_start);

        EarthMath::Vec3d ray_dir = (desired_surface_start - local_hmd_pos).Normalized();
        EarthMath::Vec3d hit_kh;
        bool hit_ok = EarthMath::IntersectRayWithEarthSphere(initial_sim, local_hmd_pos, ray_dir, hit_kh);
        assert(hit_ok);
        double hit_err_m = (hit_kh - tokyo_surface_kh).Length();
        std::printf("[Test 6a] Raycast Ping on Earth Sphere (Tokyo): HitError = %.4e m\n", hit_err_m);
        assert(hit_err_m < 1e-3);

        // 6a'. Controller ping gesture uses the strict raycast: same hit on the ground, but aiming
        // straight up (away from the planet) must miss so releasing there cancels the ping.
        EarthMath::Vec3d strict_hit_kh;
        assert(EarthMath::RaycastEarthFromStart(initial_sim, local_hmd_pos, ray_dir, strict_hit_kh));
        assert((strict_hit_kh - tokyo_surface_kh).Length() < 1e-3);
        EarthMath::Vec3d up_start = initial_sim.rotation.Rotate(tokyo_surface_kh.Normalized());
        assert(!EarthMath::RaycastEarthFromStart(initial_sim, local_hmd_pos, up_start, strict_hit_kh));
        std::printf("[Test 6a'] Strict controller raycast: ground hit matches, sky aim misses: OK\n");

        // 6b. Test Remote Peer Broadcasting a Location Ping (Grand Canyon) & Teleporting to Ping
        EarthMath::Vec3d canyon_kh = EarthMath::LatLonAltToKeyhole(36.0544, -112.1401, 0.0);
        EarthNet::PingPacket ping_pkt = {};
        ping_pkt.hdr.type = EarthNet::kPacketPing;
        ping_pkt.hdr.sender_id = kPeerExplorer;
        ping_pkt.hdr.session_token = net.GetCurrentSessionToken();
        ping_pkt.hdr.seq = 1;
        std::snprintf(ping_pkt.sender_name, sizeof(ping_pkt.sender_name), "TokyoGuide");
        ping_pkt.viewer_scale = 2500.0;
        ping_pkt.ping_pos_kh = canyon_kh;
        ping_pkt.planet_rot = EarthMath::ComputeLocalHorizonRotation(canyon_kh);
        ping_pkt.color_rgb[0] = 1.0f;
        ping_pkt.color_rgb[1] = 0.8f;
        ping_pkt.color_rgb[2] = 0.2f;
        net.InjectTestPacket(kPeerExplorer, &ping_pkt, sizeof(ping_pkt));

        EarthNet::LocationPingInfo latest_ping;
        assert(net.GetLatestPing(latest_ping));
        assert(latest_ping.sender_id == kPeerExplorer);
        assert(latest_ping.sender_name == "TokyoGuide");
        assert(std::fabs(latest_ping.lat_deg - 36.0544) < 1e-2);
        assert(std::fabs(latest_ping.lon_deg - (-112.1401)) < 1e-2);

        bool tp_ping_ok = net.RequestTeleportToPing(kPeerExplorer, local_hmd_pos, local_hmd_rot);
        assert(tp_ping_ok);
        EarthMath::Sim3d tp_ping_sim;
        assert(net.ConsumePendingTeleportSim3d(tp_ping_sim));
        assert(!net.ConsumePendingTeleportSim3d(tp_ping_sim)); // Consumed once

        EarthMath::Vec3d canyon_in_start = tp_ping_sim.TransformPointFromKeyholeToStart(canyon_kh);
        EarthMath::Vec3d expected_ping_start = local_hmd_pos + EarthMath::Vec3d{0.0, -0.45, -1.60};
        double tp_ping_err = (canyon_in_start - expected_ping_start).Length();
        std::printf("[Test 6b] Teleport to Ping ('%s' at %.2f, %.2f): StartSpaceError=%.2e m, Scale=%.1fx\n",
                    latest_ping.sender_name.c_str(), latest_ping.lat_deg, latest_ping.lon_deg,
                    tp_ping_err, tp_ping_sim.GetViewerScale());
        assert(tp_ping_err < 1e-6);
        assert(std::fabs(tp_ping_sim.GetViewerScale() - 2500.0) < 1e-3);

        // 6c. Test Teleporting directly to a Connected Remote Player
        EarthMath::Vec3d rio_kh = EarthMath::LatLonAltToKeyhole(-22.9519, -43.2105, 710.0); // Christ the Redeemer, Rio
        EarthNet::PosePacket rio_pose = {};
        rio_pose.hdr.type = EarthNet::kPacketPose;
        rio_pose.hdr.sender_id = kPeerExplorer;
        rio_pose.hdr.session_token = net.GetCurrentSessionToken();
        rio_pose.hdr.seq = 1;
        std::snprintf(rio_pose.player_name, sizeof(rio_pose.player_name), "TokyoGuide");
        rio_pose.viewer_scale = 15.0;
        rio_pose.hmd_pos_kh = rio_kh;
        rio_pose.hmd_rot_kh = {0.0, 0.0, 0.0, 1.0};
        rio_pose.planet_rot = EarthMath::ComputeLocalHorizonRotation(rio_kh);
        net.InjectTestPacket(kPeerExplorer, &rio_pose, sizeof(rio_pose));

        bool tp_player_ok = net.RequestTeleportToPlayer(kPeerExplorer, local_hmd_pos, local_hmd_rot);
        assert(tp_player_ok);
        EarthMath::Sim3d tp_player_sim;
        assert(net.ConsumePendingTeleportSim3d(tp_player_sim));

        EarthMath::Vec3d player_in_start = tp_player_sim.TransformPointFromKeyholeToStart(rio_kh);
        EarthMath::Vec3d expected_player_start = local_hmd_pos + EarthMath::Vec3d{0.0, 0.0, -1.60};
        double tp_player_err = (player_in_start - expected_player_start).Length();
        std::printf("[Test 6c] Teleport to Player ('TokyoGuide' in Rio): StartSpaceError=%.2e m, Scale=%.1fx\n",
                    tp_player_err, tp_player_sim.GetViewerScale());
        assert(tp_player_err < 1e-6);
        assert(std::fabs(tp_player_sim.GetViewerScale() - 15.0) < 1e-3);

        net.CloseServerOrLeave();
        net.Shutdown();
    }

    std::printf("=== ALL TESTS PASSED SUCCESSFULLY ===\n");
    return 0;
}
