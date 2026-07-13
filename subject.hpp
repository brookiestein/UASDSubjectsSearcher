#ifndef SUBJECT_H
#define SUBJECT_H

#include <string>
#include <vector>

struct Subject {
    const std::vector<std::string> headers {"NRC",     "Asignatura", "Profesor",
                                            "Sección", "Modalidad",  "Campus",
                                            "Horario", "Días"};
    std::string nrc;
    std::string name;
    std::string teacher;
    std::string section;
    std::string mode;
    std::string campus;
    std::string schedule;
    std::string days;
    auto operator<=>(const Subject &rhs) const noexcept
    {
        return nrc <=> rhs.nrc;
    }
    auto operator==(const Subject &rhs) const noexcept
    {
        return nrc == rhs.nrc;
    }
};

#endif // SUBJECT_H