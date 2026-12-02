// Evaluate the built-in rebound response on every recorded cushion contact.
//
//   rebound_error_map <live-calibration-data/sessions> > contacts.csv
//
// For each stored contact the measured incoming direction is reflected and
// passed through ReboundCalibration exactly as PhysicsEngine does, once
// without and once with the side-spin adjustment. Angles are measured from
// the cushion normal, unsigned, so a positive error means the prediction
// leaves the rail at a wider (more tangential) angle than the ball did.
// Nothing is fitted or changed.

#include "ShotFile.h"

#include "ReboundCalibration.h"
#include "TrajectoryValidator.h"

#include <cmath>
#include <iomanip>
#include <iostream>

namespace
{
    double unsignedAngle(cv::Point2f direction, cv::Point2f normal)
    {
        return std::abs(shotfile::angleFromNormal(direction, normal));
    }

    const char* sourceName(shotfile::SpinSource source)
    {
        switch (source)
        {
        case shotfile::SpinSource::Dial: return "dial";
        case shotfile::SpinSource::Keypad: return "keypad";
        case shotfile::SpinSource::Unknown: return "unknown";
        default: return "legacy";
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: rebound_error_map <sessions directory>\n";
        return 2;
    }

    std::cout << std::setprecision(6)
        << "session,shot,contact,wall,previous_wall,first_wall,power,speed_heights_per_s,"
           "spin_source,side_spin,tip_y,in_deg,out_deg,tangent_ratio,"
           "predicted_plain_deg,predicted_spin_deg,error_plain_deg,error_spin_deg,"
           "signed_error_spin_deg,dial_age_s,"
           // Vectors for refitting the side-spin response offline.
           "normal_x,normal_y,plain_x,plain_y,observed_x,observed_y\n";
    int shots = 0, contacts = 0;
    for (const auto& file : shotfile::list(argv[1]))
    {
        const auto shot = shotfile::read(file);
        if (!shot || shot->contacts.empty())
            continue;
        ++shots;
        ReboundCalibration::ReboundState state;
        const auto firstNormal = shotfile::normalForWall(shot->contacts.front().wall);
        for (std::size_t i = 0; i < shot->contacts.size(); ++i)
        {
            const auto& contact = shot->contacts[i];
            const auto normal = shotfile::normalForWall(contact.wall);
            if (normal == cv::Point2f{} || cv::norm(contact.incoming) <= 0.0 || cv::norm(contact.outgoing) <= 0.0)
                break;
            ++contacts;

            const auto reflected = contact.incoming - normal * (2.0f * contact.incoming.dot(normal));
            const auto plain = ReboundCalibration::adjustDirection(
                reflected, normal, static_cast<int>(i), &firstNormal, shot->power, state);
            const auto spun = ReboundCalibration::applySideSpin(plain, normal, shot->sideSpin, static_cast<int>(i));

            const double in = unsignedAngle(contact.incoming, normal);
            const double out = unsignedAngle(contact.outgoing, normal);
            // Outgoing over incoming tangential slope. Mirror reflection is 1.
            const double tangentRatio = std::tan(out / shotfile::degrees) / std::tan(in / shotfile::degrees);
            const double predictedPlain = unsignedAngle(plain, normal);
            const double predictedSpin = unsignedAngle(spun, normal);

            std::cout << file.parent_path().filename().string() << ',' << file.stem().string() << ','
                << (i + 1) << ',' << shotfile::wallName(contact.wall) << ','
                << (i ? shotfile::wallName(shot->contacts[i - 1].wall) : "") << ','
                << shotfile::wallName(shot->contacts.front().wall) << ','
                << (shot->power ? *shot->power : -1.0f) << ','
                << cv::norm(contact.incoming) / shot->rect.height << ','
                << sourceName(shot->spinSource) << ',' << shot->sideSpin << ','
                << (shot->tip ? shot->tip->y : 0.0f) << ','
                << in << ',' << out << ',' << (in > 0.5 ? tangentRatio : std::nan("")) << ','
                << predictedPlain << ',' << predictedSpin << ','
                << (predictedPlain - out) << ',' << (predictedSpin - out) << ','
                << TrajectoryValidator::signedDirectionError(contact.outgoing, spun) << ','
                << (shot->dialAge ? *shot->dialAge : std::nan("")) << ','
                << normal.x << ',' << normal.y << ',' << plain.x << ',' << plain.y << ','
                << contact.outgoing.x / cv::norm(contact.outgoing) << ','
                << contact.outgoing.y / cv::norm(contact.outgoing) << '\n';
        }
    }
    std::cerr << "shots " << shots << ", contacts " << contacts << '\n';
    return 0;
}
