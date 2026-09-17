import { Component } from 'react';
import PropTypes from 'prop-types';

import withWidth, { SMALL } from 'helpers/with-width';
import { Form } from 'components';

const schema = {
  "title": "Tariff Plan Configuration",
  "type": "object",
  "properties": {
    "plan_id": {
      "type": "string",
      "title": "Plan ID*",
      "required": true,
      "pattern": "^[a-zA-Z0-9_-]+$",
      "maxLength": 64,
      "messages": {
        "pattern": "Only alphanumeric, hyphens, and underscores are allowed"
      }
    },
    "status": {
      "type": "string",
      "title": "Status",
      "enum": ["active", "disabled"],
      "default": "active"
    },
    "quota_per_grant_value": {
      "type": "number",
      "title": "Default Quota per Grant*",
      "default": 10
    },
    "quota_per_grant_unit": {
      "type": "string",
      "title": "Unit",
      "enum": ["bytes", "KB", "MB", "GB", "TB"],
      "default": "MB"
    },
    "validity_time_value": {
      "type": "number",
      "title": "Default Validity Time*",
      "default": 1
    },
    "validity_time_unit": {
      "type": "string",
      "title": "Unit",
      "enum": ["s", "min", "h"],
      "default": "min"
    },
    "volume_threshold_value": {
      "type": "number",
      "title": "Default Volume Threshold*",
      "default": 5
    },
    "volume_threshold_unit": {
      "type": "string",
      "title": "Unit",
      "enum": ["bytes", "KB", "MB", "GB", "TB"],
      "default": "MB"
    },
    "rules": {
      "type": "array",
      "title": "Rules",
      "maxItems": 32,
      "messages": {
        "maxItems": "32 Rules are supported"
      },
      "items": {
        "type": "object",
        "properties": {
          "rule_id": {
            "type": "string",
            "title": "Rule ID*",
            "required": true,
            "pattern": "^[a-zA-Z0-9_-]+$",
            "messages": {
              "pattern": "Only alphanumeric, hyphens, and underscores are allowed"
            }
          },
          "apn": {
            "type": "string",
            "title": "APN"
          },
          "rating_group": {
            "type": "number",
            "title": "Rating Group"
          },
          "service_identifier": {
            "type": "number",
            "title": "Service Identifier"
          },
          "charging_type": {
            "type": "string",
            "title": "Charging Type*",
            "enum": ["data_volume", "free", "voice_time", "sms_event"],
            "default": "data_volume",
            "required": true
          },
          "unit": {
            "type": "string",
            "title": "Unit*",
            "enum": ["octets", "seconds", "events"],
            "enumNames": ["octets (bytes)", "seconds", "events"],
            "default": "octets",
            "required": true
          },
          "quota_per_grant_value": {
            "type": "number",
            "title": "Quota per Grant"
          },
          "quota_per_grant_unit": {
            "type": "string",
            "title": "Unit",
            "enum": ["bytes", "KB", "MB", "GB", "TB"],
            "default": "MB"
          },
          "validity_time_value": {
            "type": "number",
            "title": "Validity Time"
          },
          "validity_time_unit": {
            "type": "string",
            "title": "Unit",
            "enum": ["s", "min", "h"],
            "default": "min"
          },
          "volume_threshold_value": {
            "type": "number",
            "title": "Volume Threshold"
          },
          "volume_threshold_unit": {
            "type": "string",
            "title": "Unit",
            "enum": ["bytes", "KB", "MB", "GB", "TB"],
            "default": "MB"
          },
          "priority": {
            "type": "number",
            "title": "Priority (1-255)",
            "minimum": 1,
            "maximum": 255
          },
          "status": {
            "type": "string",
            "title": "Status",
            "enum": ["active", "disabled"],
            "default": "active"
          }
        }
      }
    }
  }
};

const uiSchema = {
  "plan_id": {
    classNames: "col-xs-12",
  },
  "status": {
    classNames: "col-xs-6",
  },
  "quota_per_grant_value": {
    classNames: "col-xs-3",
  },
  "quota_per_grant_unit": {
    classNames: "col-xs-3",
  },
  "validity_time_value": {
    classNames: "col-xs-3",
  },
  "validity_time_unit": {
    classNames: "col-xs-3",
  },
  "volume_threshold_value": {
    classNames: "col-xs-3",
  },
  "volume_threshold_unit": {
    classNames: "col-xs-3",
  },
  "rules": {
    classNames: "col-xs-12",
    "items": {
      "rule_id": {
        classNames: "col-xs-6",
      },
      "apn": {
        classNames: "col-xs-6",
      },
      "rating_group": {
        classNames: "col-xs-6",
      },
      "service_identifier": {
        classNames: "col-xs-6",
      },
      "charging_type": {
        classNames: "col-xs-6",
      },
      "unit": {
        classNames: "col-xs-6",
      },
      "quota_per_grant_value": {
        classNames: "col-xs-6",
      },
      "quota_per_grant_unit": {
        classNames: "col-xs-6",
      },
      "validity_time_value": {
        classNames: "col-xs-6",
      },
      "validity_time_unit": {
        classNames: "col-xs-6",
      },
      "volume_threshold_value": {
        classNames: "col-xs-6",
      },
      "volume_threshold_unit": {
        classNames: "col-xs-6",
      },
      "priority": {
        classNames: "col-xs-6",
      },
      "status": {
        classNames: "col-xs-6",
      }
    }
  }
}

class Edit extends Component {
  static propTypes = {
    visible: PropTypes.bool,
    action: PropTypes.string,
    formData: PropTypes.object,
    isLoading: PropTypes.bool,
    validate: PropTypes.func,
    onHide: PropTypes.func,
    onSubmit: PropTypes.func,
    onError: PropTypes.func
  }

  constructor(props) {
    super(props);

    this.state = this.getStateFromProps(props);
  }

  componentWillReceiveProps(nextProps) {
    this.setState(this.getStateFromProps(nextProps));
  }

  getStateFromProps(props) {
    const {
      action,
      width,
      formData,
    } = props;

    let state = {
      schema,
      uiSchema,
      formData,
    };

    if (action === 'update') {
      state.uiSchema = Object.assign(state.uiSchema, {
        "plan_id": {
          "ui:disabled": true
        }
      });
    } else if (width !== SMALL) {
      state.uiSchema = Object.assign(state.uiSchema, {
        "plan_id": {
          "ui:autofocus": true
        }
      });
    }

    return state;
  }

  render() {
    const {
      visible,
      action,
      isLoading,
      validate,
      onHide,
      onSubmit,
      onError
    } = this.props;

    const {
      formData
    } = this.state;

    return (
      <Form
        visible={isLoading ? false : visible}
        title={(action === 'update') ? 'Edit Tariff Plan' : 'Create Tariff Plan'}
        schema={this.state.schema}
        uiSchema={this.state.uiSchema}
        formData={formData}
        isLoading={isLoading}
        validate={validate}
        onHide={onHide}
        onSubmit={onSubmit}
        onError={onError}/>
    )
  }
}

export default withWidth()(Edit);
