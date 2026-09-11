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
    "quota_per_grant": {
      "type": "integer",
      "title": "Default Quota per Grant (bytes)",
      "default": 10485760
    },
    "validity_time": {
      "type": "integer",
      "title": "Default Validity Time (seconds)",
      "default": 3600
    },
    "volume_threshold": {
      "type": "integer",
      "title": "Default Volume Threshold (bytes)",
      "default": 5242880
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
            "type": "integer",
            "title": "Rating Group"
          },
          "service_identifier": {
            "type": "integer",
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
          "quota_per_grant": {
            "type": "integer",
            "title": "Quota per Grant"
          },
          "validity_time": {
            "type": "integer",
            "title": "Validity Time (seconds)"
          },
          "volume_threshold": {
            "type": "integer",
            "title": "Volume Threshold"
          },
          "priority": {
            "type": "integer",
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
  "quota_per_grant": {
    classNames: "col-xs-6",
  },
  "validity_time": {
    classNames: "col-xs-6",
  },
  "volume_threshold": {
    classNames: "col-xs-6",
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
      "quota_per_grant": {
        classNames: "col-xs-4",
      },
      "validity_time": {
        classNames: "col-xs-4",
      },
      "volume_threshold": {
        classNames: "col-xs-4",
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
